#ifndef TALKMAN_ISP_IOCTL_OBSERVER_CORE_H
#define TALKMAN_ISP_IOCTL_OBSERVER_CORE_H
#include "isp_ioctl_capture.h"
#include <errno.h>
#include <stdlib.h>
#include <time.h>
_Static_assert(sizeof(void*)==4,"Pinned VFE list ABI requires ARM32 pointers");
#define VFE_NATIVE_LIST_REQUEST 0xc01456ceu
#define VFE_OBSERVED_LIST 1u
#define VFE_READ_VALUES_RETURNED 2u
#define VFE_READ_MATCHES_PROGRAM 4u
#define VFE_PHYSICAL_FRAME_UNBOUND 8u
#define VFE_AUGMENTED_READ_LIST 16u
#define VFE_READ_CANARY 0xa5a5a5a5u
#ifndef VFE_TEMP_ALLOC
#define VFE_TEMP_ALLOC calloc
#define VFE_TEMP_FREE free
#endif
struct vfe_fd_identity {uint64_t device,inode;};
struct vfe_ioctl_record {
 uint64_t before_us,native_done_us;
 struct vfe_fd_identity identity;
 uint32_t flags,node_index,registers[7],readback[7];
 int32_t fd,native_return,native_errno;
};
typedef int(*vfe_ioctl_fn)(int,unsigned long,void*);
typedef int(*vfe_identity_fn)(int,struct vfe_fd_identity*);
typedef int(*vfe_budget_fn)(void);
typedef void(*vfe_emit_fn)(const struct vfe_ioctl_record*);
struct vfe_atomic_plan {
 struct vfe_list32 nodes[100];uint32_t original[99];
 struct vfe_reg32 read_command;uint32_t expected[7],returned[7];
 unsigned count,target;
};
static uint64_t vfe_observe_now(void){
 struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
 return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;
}
static int vfe_range_valid(uint32_t address,uint32_t bytes){return !bytes||(address&&(uint64_t)address+bytes<=0x100000000ull);}
static int vfe_overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m){return n&&m&&(uint64_t)a+n>b&&(uint64_t)b+m>a;}
/* Own headers only. All original command/data pointers and order stay intact.
 * A final original node MUST follow the inserted read. Frame-sensitive command
 * kinds and original READs are unsupported. READ outputs could alias and
 * change later descriptors/payloads after validation. No caller-owned header
 * or payload is ever edited. */
static int vfe_prepare_atomic(const void *head,struct vfe_atomic_plan *p){
 uintptr_t at=(uintptr_t)head;unsigned found=0;
 if(!head)return 1;
 for(unsigned i=0;i<99;i++){
  for(unsigned j=0;j<i;j++)if(p->original[j]==at)return 1;
  p->original[i]=at;if(vfe_copy_memory(p->nodes+i,(void*)at,20))return 1;
  if(!p->nodes[i].next){p->count=i+1;break;}
  if(p->nodes[i].next_size!=20)return 1;at=p->nodes[i].next;
 }
 if(!p->count)return 1;
 for(unsigned i=0;i<p->count;i++){
  const struct vfe_cfg32 *c=&p->nodes[i].cfg;
  if(!c->num_cfg||c->num_cfg>64||!vfe_range_valid(c->commands,c->num_cfg*16u)||!vfe_range_valid(c->data,c->cmd_len))return 1;
  for(unsigned j=0;j<p->count;j++)if(vfe_overlap(c->data,c->cmd_len,p->original[j],20)||vfe_overlap(c->commands,c->num_cfg*16u,p->original[j],20))return 1;
  for(unsigned k=0;k<c->num_cfg;k++){
   struct vfe_reg32 r;if(vfe_copy_memory(&r,(void*)(uintptr_t)(c->commands+k*16u),16))return 1;
   if(r.type>9||r.type==2||r.type==7||r.type==8||r.type==9||(!c->cmd_len&&r.type!=3))return 1;
   if(r.type<=2){
    if(!r.length||(r.offset&3)||(r.data_offset&3)||(uint64_t)r.offset+r.length>0x100000000ull||(uint64_t)r.data_offset+r.length>c->cmd_len)return 1;
    int target=c->num_cfg==1&&c->cmd_len==28&&r.type==0&&r.offset==0x424&&r.data_offset==0&&r.length==28;
    if(target){if(++found!=1||vfe_copy_memory(p->expected,(void*)(uintptr_t)c->data,28))return 1;p->target=i;}
    else if(r.type<=1&&vfe_overlap(r.offset,r.length,0x424,28))return 1;
   }
   if(r.type==3&&r.offset>=0x424&&r.offset<0x440)return 1;
  }
 }
 if(found!=1||p->target+1>=p->count)return 1;
 for(unsigned i=0;i<p->count;i++)p->nodes[i].next=i+1<p->count?(uintptr_t)&p->nodes[i+1]:0;
 struct vfe_list32 *read=&p->nodes[p->count];
 p->read_command=(struct vfe_reg32){0x424,0,28,2};
 for(unsigned i=0;i<7;i++)p->returned[i]=VFE_READ_CANARY;
 *read=(struct vfe_list32){{1,28,(uintptr_t)p->returned,(uintptr_t)&p->read_command},p->nodes[p->target].next,20};
 p->nodes[p->target].next=(uintptr_t)read;p->nodes[p->target].next_size=20;return 0;
}
static int vfe_observe_ioctl_atomic(int fd,unsigned long request,void *argument,unsigned mode,
 vfe_ioctl_fn original,vfe_identity_fn identity,vfe_budget_fn budget,vfe_emit_fn emit){
 if((mode!=1&&mode!=2)||request!=VFE_NATIVE_LIST_REQUEST)return original(fd,request,argument);
 int entry_errno=errno;struct vfe_ioctl_record r={0};r.fd=fd;r.before_us=vfe_observe_now();
 int known=r.before_us&&!identity(fd,&r.identity);struct vfe_atomic_plan *plan=NULL;
 if(known&&mode==2){
  plan=VFE_TEMP_ALLOC(1,sizeof(*plan));
  if(plan&&(vfe_prepare_atomic(argument,plan)||!budget())){VFE_TEMP_FREE(plan);plan=NULL;}
 }
 errno=entry_errno;int result=original(fd,request,plan?(void*)plan->nodes:argument),saved=errno;
 r.native_return=result;r.native_errno=saved;r.native_done_us=vfe_observe_now();
 struct vfe_fd_identity after;struct vfe_demux_packet packet;
 if(!known||result<0||r.native_done_us<r.before_us||identity(fd,&after)||after.device!=r.identity.device||after.inode!=r.identity.inode)goto done;
 if(mode==1){
  if(vfe_extract_demux(argument,&packet))goto done;
  r.flags=VFE_OBSERVED_LIST|VFE_PHYSICAL_FRAME_UNBOUND;r.node_index=packet.node_index;memcpy(r.registers,packet.registers,28);
 }else{
  if(!plan)goto done;r.flags=VFE_OBSERVED_LIST|VFE_PHYSICAL_FRAME_UNBOUND|VFE_AUGMENTED_READ_LIST;r.node_index=plan->target;
  memcpy(r.registers,plan->expected,28);memcpy(r.readback,plan->returned,28);
  unsigned returned=0;for(unsigned i=0;i<7;i++)returned+=r.readback[i]!=VFE_READ_CANARY;
  if(returned==7){r.flags|=VFE_READ_VALUES_RETURNED;if(!memcmp(r.registers,r.readback,28))r.flags|=VFE_READ_MATCHES_PROGRAM;}
 }
 emit(&r);
done:
 if(plan)VFE_TEMP_FREE(plan);errno=saved;return result;
}
#endif
