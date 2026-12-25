/* Frozen AF-port ABI: event kind+0,identity+4,direction+8,module kind+12,
 * payload+20. Stats extension+8 -> heap header (frame+8,mask+12,20B entries).
 * BF/BG/BHIST use completed ISP44 heap data. The optional PDAF observer
 * copies bounded data synchronously from a completed V4L2 meta divert.
 *
 * Lock order: AF controller -> measurement cache. The event observer NEVER
 * takes the AF controller mutex or invokes native handlers under our locks.
 * Its registry has independent lifetime, so AF-object memset cannot race an
 * event already dispatched through this callback. Condition waits release
 * only the measurement lock; the AF object remains owned by its caller.
 */
typedef int (*af_event_fn)(void *,void *);
static af_event_fn native_af_event;
struct af_measure_port {
 void *port;
 unsigned epoch;
 struct af_measure_cache measured;
 struct af_rgb_cache rgb;
 struct af_pd_sample pd[4];
 unsigned pd_reports;
};
static struct af_measure_port measure_ports[4];
static pthread_mutex_t measure_guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t measure_ready;
static pthread_once_t measure_once=PTHREAD_ONCE_INIT;
static int measure_cond_ok;
static void af_measure_cond_init(void){
 pthread_condattr_t a;if(pthread_condattr_init(&a))return;
 if(!pthread_condattr_setclock(&a,CLOCK_MONOTONIC)&&!pthread_cond_init(&measure_ready,&a))measure_cond_ok=1;
 pthread_condattr_destroy(&a);
}
/* Clark iface 0x14eca/0x14f58/0x14f6e supplies address, v4l2_buffer and
 * ISP sequence. AF port 0x21d70 accepts metadata kind 2. Payload bytes
 * are readable only during the divert and within the completed plane. */
_Static_assert(offsetof(struct v4l2_buffer,sequence)==0x2c,"Clark V4L2 sequence offset");
_Static_assert(sizeof(struct v4l2_buffer)==0x44,"Clark V4L2 buffer size");
enum {
 AF_PD_CLARK_RDI_CAPACITY = 21376,
 AF_PD_DIAG_CHUNK = 400,
};
#define AF_PD_LAYOUT_PENDING UINT32_MAX

/* Copy the native RDI mmap extent in bounded log records. This is diagnostic
 * data and never reaches the AF sample cache. */
static void af_measure_pd_diagnostic(const uint8_t *raw, uint32_t identity,
                                     uint32_t frame, uint32_t index, uint32_t used)
{
 static const char digits[] = "0123456789abcdef";
 char hex[2 * AF_PD_DIAG_CHUNK + 1];
 for(unsigned offset=0;offset<AF_PD_CLARK_RDI_CAPACITY;){
  unsigned count=AF_PD_CLARK_RDI_CAPACITY-offset;
  if(count>AF_PD_DIAG_CHUNK)count=AF_PD_DIAG_CHUNK;
  for(unsigned j=0;j<count;++j){
   uint8_t value=raw[offset+j];
   hex[2*j]=digits[value>>4];
   hex[2*j+1]=digits[value&15];
  }
  hex[2*count]='\0';
  LOG("PDAF2_RDI id=%08x frame=%u idx=%u used=%u offset=%u hex=%s",
      identity,frame,index,used,offset,hex);
  offset+=count;
 }
}

static inline int af_native_modes_requested(void)
{
 if (af_pd_property(TALKMAN_NATIVE_MODES_PROP))
  return 1;
 char value[PROP_VALUE_MAX] = {0};
 __system_property_get(TALKMAN_RE16_NATIVE_MODES_PROP, value);
 return talkman_re16_nativemodes_parse(value) > 0;
}
static void af_measure_pd_event(struct af_measure_port *m,const void *event,uint32_t identity)
{
 const void *divert=(const void *)(uintptr_t)get32(event,20);
 if(!divert||get32(divert,0x74)!=2)return;
 struct v4l2_buffer buffer;
 memcpy(&buffer,(const uint8_t *)divert+0xc,sizeof(buffer));
 uint32_t frame=buffer.sequence,used=0,capacity=0;
 const uint8_t *raw=(const uint8_t *)(uintptr_t)get32(divert,4);
 if(buffer.type==V4L2_BUF_TYPE_VIDEO_CAPTURE){
  used=buffer.bytesused;capacity=buffer.length;
 }else if(buffer.type==V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE&&buffer.length==1&&buffer.m.planes&&
          !buffer.m.planes[0].data_offset){
  used=buffer.m.planes[0].bytesused;capacity=buffer.m.planes[0].length;
 }
 /* On Clark +4 may also be the inline plane array. USERPTR is the
  * shared fd for this queue. Check the completed, CPU-readable branch. */
 const int native_rdi=af_native_modes_requested()&&
     af_pd_property(TALKMAN_NATIVE_PDAF_PROP);
 int native_capacity=0;
 if(native_rdi){
  for(unsigned i=0;i<TALKMAN_NATIVE_MODE_COUNT;++i)
   native_capacity|=capacity==4*talkman_native_modes[i].width;
  for(unsigned i=0;i<TALKMAN_NATIVE_EXT_MODE_COUNT;++i)
   native_capacity|=capacity==4*talkman_native_ext_modes[i].width;
 }
 int mapped=frame&&raw&&(uintptr_t)raw%4096==0&&
     buffer.type==V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE&&
     buffer.memory==V4L2_MEMORY_USERPTR&&buffer.length==1&&buffer.m.planes&&
     !buffer.m.planes[0].data_offset&&(capacity==AF_PD_CLARK_RDI_CAPACITY||native_capacity)&&used<=capacity&&
     !(buffer.flags&V4L2_BUF_FLAG_ERROR)&&
     buffer.m.planes[0].m.userptr==get32(divert,8)&&
     (uintptr_t)raw!=(uintptr_t)buffer.m.planes+480;
 const int rdi=af_pd_rdi_enabled();
 struct af_pd_sample *sample=m->pd+frame%4;
 uint8_t compact[AF_PD_COMPACT_BYTES];
 const unsigned stride=rdi&&mapped
     ? af_pd_rdi_compact_stride(compact,raw,used?used:capacity) : 0;
 const int usable=rdi
     ? stride!=0
     : frame&&raw&&used>=AF_PD_PACKED_BYTES&&used<=capacity&&
         af_pd_compact(compact,raw,AF_PD_PACKED_BYTES)==0;
 unsigned report=m->pd_reports++;
 const int report_census=report<8||(rdi&&report%120==0);
 const int quiet=report_census&&talkman_preview_quiet();
 if(report_census&&!quiet){
  const unsigned min_conf=af_pd_min_confidence();
  unsigned phased=0,confident=0,confident_min=0;
  if(usable){
   af_pd_compact_census(compact,&phased,&confident);
   af_pd_compact_census_min(compact,min_conf,&phased,&confident_min);
  }
  LOG("PDAF_DIVERT frame=%u type=%u used=%u bytesused=%u capacity=%u usable=%d rdi=%d"
      " stride=%u phased=%u confident=%u confidentMin=%u minConf=%u",
      frame,buffer.type,usable?(stride?stride:5)*(1+AF_PD_CELLS):0,used,capacity,usable,rdi,
      stride,phased,confident,confident_min,min_conf);
 }
 if(report<8&&!quiet&&af_pd_property("persist.camera.talkman.pdafdiag")){
  LOG("PDAF2_DIVERT id=%08x frame=%u idx=%u memory=%u planes=%u"
      " flags=0x%x used=%u capacity=%u mapped=%d",
      identity,frame,buffer.index,buffer.memory,buffer.length,buffer.flags,
      used,capacity,mapped);
  if(mapped&&capacity==AF_PD_CLARK_RDI_CAPACITY&&report<2)
   af_measure_pd_diagnostic(raw,identity,frame,buffer.index,used);
 }
 if(!usable)return;
 *sample=(struct af_pd_sample){.magic=AF_PD_WIRE_MAGIC,.frame=frame,
    .identity=identity,.received_us=af_pd_now(),
    .layout=rdi?AF_PD_LAYOUT_PENDING:AF_PD_LAYOUT_LEGACY};
 memcpy(sample->data,compact,sizeof(compact));
 if(rdi&&measure_cond_ok)pthread_cond_broadcast(&measure_ready);
}
static unsigned af_measure_pd_reports(struct af_live *s)
{
 pthread_mutex_lock(&measure_guard);
 unsigned reports=measure_ports[s-slots].pd_reports;
 pthread_mutex_unlock(&measure_guard);
 return reports;
}
static int af_measure_attach_pd(struct af_live *s,uint32_t frame,
                                enum af_pd_layout layout,struct af_pd_sample *out)
{
 pthread_mutex_lock(&measure_guard);
 struct af_measure_port *m=measure_ports+(s-slots);
 struct af_pd_sample *sample=m->pd+frame%4;
 const unsigned epoch=m->epoch;
 const int rdi=layout!=AF_PD_LAYOUT_LEGACY;
 if(rdi&&m->port&&measure_cond_ok&&(sample->frame!=frame||!sample->magic)){
  /* On v22 the same-frame RDI divert can arrive a few ms after BF. */
  struct timespec limit;
  clock_gettime(CLOCK_MONOTONIC,&limit);
  limit.tv_nsec+=12000000;
  if(limit.tv_nsec>=1000000000){++limit.tv_sec;limit.tv_nsec-=1000000000;}
  while(m->epoch==epoch&&(sample->frame!=frame||!sample->magic))
   if(pthread_cond_timedwait(&measure_ready,&measure_guard,&limit))break;
 }
 int found=0;
 uint32_t expected=rdi?AF_PD_LAYOUT_PENDING:AF_PD_LAYOUT_LEGACY;
 if(m->port&&m->epoch==epoch&&sample->layout==expected){
  *out=*sample;out->layout=layout;
  found=af_pd_sample_valid(out,frame,m->measured.session,af_pd_now());
  if(found)sample->magic=0;
 }
 pthread_mutex_unlock(&measure_guard);
 return found;
}
static int af_measure_event(void *port,void *event) {
 af_event_fn original=__atomic_load_n(&native_af_event,__ATOMIC_ACQUIRE);
 if(!event||get32(event,8)!=1)return original?original(port,event):0;
 uint32_t kind=get32(event,0),type=get32(event,12);
 int pd=kind==2&&type==0x3d&&af_pd_enabled();
 if(!pd&&!((kind==1&&(type==1||type==2))||(kind==2&&(type==12||type==26))))return original?original(port,event):0;
 pthread_mutex_lock(&measure_guard);struct af_measure_port *m=NULL;
 for(unsigned i=0;i<4;++i)if(measure_ports[i].port==port){m=measure_ports+i;break;}
 if(m){
  void *priv=(void *)(uintptr_t)get32(port,0x3c);uint32_t identity=get32(event,4);
  if(priv&&(get32(priv,0)&0xffff0000u)==(identity&0xffff0000u)){
   if(kind==1){af_measure_clear(&m->measured,identity);af_rgb_clear(&m->rgb,identity);
    memset(m->pd,0,sizeof(m->pd));m->pd_reports=0;++m->epoch;
    if(measure_cond_ok)pthread_cond_broadcast(&measure_ready);}
   if(pd)af_measure_pd_event(m,event,identity);
   if(kind==2&&type==12){
    const void *awb=(const void *)(uintptr_t)get32(event,20);
    if(awb){float gains[3];memcpy(gains,(const uint8_t *)awb+8,12);af_measure_wb(&m->measured,identity,gains,now_us());}
   }
   if(kind==2&&type==26){
    const void *ext=(const void *)(uintptr_t)get32(event,20);
    const void *header=ext?(const void *)(uintptr_t)get32(ext,8):NULL;
    if(header&&(get32(header,12)&(1u<<7))&&get32(header,0x9c)==7&&
       get32(header,0xa4)==0x3cc28u&&get32(header,0xa8)==0x3cc28u){
     const void *bg=(const void *)(uintptr_t)get32(header,0xa0);
     if(bg&&!get32(bg,0x3cc24)&&!af_rgb_store(&m->rgb,identity,get32(header,8),bg,now_us())&&measure_cond_ok)
      pthread_cond_broadcast(&measure_ready);
    }
    if(header&&(get32(header,12)&(1u<<10))&&get32(header,0xd8)==10&&
       get32(header,0xe0)==0x10008u&&get32(header,0xe4)==0x10008u){
     const void *parsed=(const void *)(uintptr_t)get32(header,0xdc);
     if(!af_measure_hist(&m->measured,identity,get32(header,8),parsed,get32(header,0xe4),now_us())&&measure_cond_ok)
      pthread_cond_broadcast(&measure_ready);
    }
   }
  }
 }
 pthread_mutex_unlock(&measure_guard);
 return original?original(port,event):0;
}
static void af_measure_install(struct af_live *s) {
 struct af_measure_port *m=measure_ports+(s-slots);
 pthread_mutex_lock(&measure_guard);if(m->port)goto done;
 /* Unknown/fixture callbacks do not imply a real MCT opaque object ID. */
 Dl_info cb_info={0};const void *cb=(const void *)(uintptr_t)get32(s->object,0x596c);
 if(!cb||!dladdr(cb,&cb_info)||!cb_info.dli_fname||
    !strstr(cb_info.dli_fname,"libmmcamera2_stats_modules.so"))goto done;
 void *port=(void *)(uintptr_t)get32(s->object,0x5968);if(!port)goto done;
 af_event_fn *slot=(af_event_fn *)((uint8_t *)port+0x40);
 af_event_fn event=__atomic_load_n(slot,__ATOMIC_ACQUIRE);Dl_info info={0};
 if(!event||!dladdr((void *)event,&info)||!info.dli_fbase||!info.dli_fname||
    !strstr(info.dli_fname,"libmmcamera2_stats_modules.so")||
    (uintptr_t)event-(uintptr_t)info.dli_fbase!=0x220d1u||
    memcmp((const void *)((uintptr_t)event&~1u),"\x2d\xe9\xf0\x43",4))goto done;
 af_event_fn previous=__atomic_load_n(&native_af_event,__ATOMIC_RELAXED);
 if(previous&&previous!=event)goto done;
 pthread_once(&measure_once,af_measure_cond_init);
 void *priv=(void *)(uintptr_t)get32(port,0x3c);if(!priv)goto done;
 af_measure_clear(&m->measured,get32(priv,0));af_rgb_clear(&m->rgb,get32(priv,0));++m->epoch;m->port=port;
 __atomic_store_n(&native_af_event,event,__ATOMIC_RELEASE);
 __atomic_store_n(slot,af_measure_event,__ATOMIC_RELEASE);
 LOG("AF_MEASURE_ATTACHED nativePort=true measuredHistogram=true measuredBG=true WB=actual-session-updates locks=independent");
done:pthread_mutex_unlock(&measure_guard);
}
static void af_measure_remove(struct af_live *s) {
 pthread_mutex_lock(&measure_guard);struct af_measure_port *m=measure_ports+(s-slots);
 if(m->port){
  af_event_fn *slot=(af_event_fn *)((uint8_t *)m->port+0x40);af_event_fn expected=af_measure_event;
  af_event_fn original=__atomic_load_n(&native_af_event,__ATOMIC_RELAXED);
  __atomic_compare_exchange_n(slot,&expected,original,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
  m->port=NULL;++m->epoch;af_measure_clear(&m->measured,0);af_rgb_clear(&m->rgb,0);
  memset(m->pd,0,sizeof(m->pd));m->pd_reports=0;
  if(measure_cond_ok)pthread_cond_broadcast(&measure_ready);
 }
 pthread_mutex_unlock(&measure_guard);
}
static int af_measure_attach_hist(struct af_live *s,struct af_request *q){
 pthread_mutex_lock(&measure_guard);struct af_measure_port *m=measure_ports+(s-slots);
 unsigned epoch=m->epoch;int attached=0;
 const struct af_measure_frame *f=af_measure_find(&m->measured,q->frame,now_us());
 const struct af_rgb_payload *rgb=af_rgb_find(&m->rgb,q->frame,now_us());
 if(s->rgb_wire)s->rgb_wire->rgb.frame=0;
 if(((!f&&m->measured.wb_received)||(!rgb&&s->rgb_wire))&&m->port&&measure_cond_ok){
  struct timespec limit;clock_gettime(CLOCK_MONOTONIC,&limit);limit.tv_nsec+=20000000;
  if(limit.tv_nsec>=1000000000){++limit.tv_sec;limit.tv_nsec-=1000000000;}
  do{
   int result=pthread_cond_timedwait(&measure_ready,&measure_guard,&limit);
   if(m->epoch!=epoch){pthread_mutex_unlock(&measure_guard);return -1;}
   f=af_measure_find(&m->measured,q->frame,now_us());rgb=af_rgb_find(&m->rgb,q->frame,now_us());if(result)break;
  }while((!f&&m->measured.wb_received)||(!rgb&&s->rgb_wire));
 }
 if(f){q->flags|=32u;memcpy(&q->histogram,&f->histogram,sizeof(q->histogram));attached=1;}
 if(rgb&&s->rgb_wire){
  if(s->rgb_reports<8&&af_native_modes_requested()){
   uint64_t count=0,sum=0;
   for(unsigned i=0;i<rgb->grid.h*rgb->grid.v;++i){
    count+=rgb->grid.count[0][i];
    sum+=rgb->grid.sum[0][i];
   }
   LOG("NATIVE_AF_BG frame=%u grid=%ux%u region=%ux%u sum0=%llu count0=%llu",
       q->frame,rgb->grid.h,rgb->grid.v,rgb->grid.region_w,rgb->grid.region_h,
       (unsigned long long)sum,(unsigned long long)count);
  }
  memcpy(&s->rgb_wire->rgb,rgb,sizeof(*rgb));
 }
 pthread_mutex_unlock(&measure_guard);return attached;
}
