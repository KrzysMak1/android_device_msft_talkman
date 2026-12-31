/* Production bridge, native output and queue. Suppress the socket thread. */
#define main flash_test_main
#include "aec_live_route_test.c"
#undef main

static unsigned video,locks;
static int props(const char *name,char *value)
{
    if (!strcmp(name,TALKMAN_AEC_VIDEO_PROP)) return sprintf(value,"%u",video);
    if (!strcmp(name,"persist.vendor.camera.talkman.re16.winlock")) return sprintf(value,"%u",locks);
    *value=0;
    return 0;
}
static void ready_stub(void) { thread_ready=1; }

static void check(unsigned front)
{
    static uint8_t ctx[0x9854],out[0xd00],hist[4*0x4000];
    static struct talkman_awb_grid bg;
    struct ae_state *s=state+front;
    unsigned ll=front?2750:6024,vt=front?99840000:600000000,fl=front?1211:3320;
    uint64_t start=now_us();
    talkman_windows_aec_stream_v1(front,start,0x10000,0);
    talkman_windows_aec_stream_v1(front,start,0x10000,1);
    setup_ctx(ctx,ll,vt,fl,0);
    setup_out(out,1,100,1,50,ll,vt,0,0,0);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    test_clock=(struct talkman_aec_timing){.version=3,.profile=front,.line_length=ll,
        .vt_clock=vt,.frame_length=fl,.monotonic_us=start};
    struct talkman_exposure_program prog={.version=2,.frame_length=fl,.coarse_lines=100,
        .gain={.version=1,.lines=100,.monotonic_us=start,.analog_q8=256,.digital_q8=256}};
    unsigned generation=s->generation;
    talkman_windows_aec_stream_v1(front,start,0x10000,3);
    assert((s->generation!=generation)==video);
    assert(s->video==(int)video && !s->win_limit);
    seed_windows_reply(s,2,10000,384,256,front?165:120,1,now_us());
    s->result.factory_base_iso=front?110:80;s->result.profile=front;
    setup_out(out,3,200,1,50,ll,vt,0,0,0);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    assert(s->applied && get32(out,8)==lines_of(10000,ll,vt));
    unsigned held=get32(out,8);
    put32(ctx,0x4808,1);
    seed_windows_reply(s,4,21000,512,256,200,1,now_us());
    setup_out(out,5,50,1,50,ll,vt,0,0,0);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    assert(get32(out,8)==held && get_float(out,4)==1.5f && get32(out,0x30)==75);
    talkman_windows_aec_submit_v2(front,start,6,0,1,&prog,&bg,hist);
    assert(s->pending && s->queued.version==4 && s->queued.locked);
    assert(s->queued.video==video && s->queued.winlock==locks && s->queued.awb_locked==locks);
    if(video&&locks){
        talkman_windows_aec_stream_v1(front,start,0x10000,1);
        assert(!s->pending && s->applied && !s->video);
        talkman_windows_aec_stream_v1(front,start,0x10000,3);
        assert(s->applied && s->video);
    }
    if(locks){
        // Last stream off, then encoder/preview on, with and without a
        // fresh sensor configuration (action 0) for this same AEC owner.
        for(int reconfigure=0;reconfigure<2;reconfigure++){
            uint64_t epoch=s->epoch;
            talkman_windows_aec_stream_v1(front,start,0x10000,2);
            assert(!s->active && !s->pending && !s->have && s->epoch!=epoch);
            if(reconfigure){
                start=now_us();
                prog.gain.monotonic_us=test_clock.monotonic_us=start;
                talkman_windows_aec_stream_v1(front,start,0x10000,0);
            }
            talkman_windows_aec_stream_v1(front,start,0x10000,video?3:1);
            setup_out(out,6,50,1,50,ll,vt,0,0,0);
            talkman_windows_aec_native(ctx,57,NULL,out,1);
            assert(get32(out,8)==held && get_float(out,4)==1.5f && get32(out,0x30)==75);
        }
        uint32_t fps[4]={0,0,15*256,30*256};
        talkman_windows_aec_native(ctx,16,fps,NULL,1);
        setup_out(out,6,50,1,50,ll,vt,0,0,0);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        assert(s->applied && get32(out,8)==held && get_float(out,4)==1.5f);
        put32(ctx,0x4808,0);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        seed_windows_reply(s,7,60000,512,256,front?220:160,1,now_us());
        s->result.factory_base_iso=front?110:80;s->result.profile=front;
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        held=get32(out,8);
        assert(held==lines_of(60000,ll,vt));
        put32(ctx,0x4808,1);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        fps[2]=30*256;
        talkman_windows_aec_native(ctx,16,fps,NULL,1);
        unsigned cap=(uint64_t)s->limits.max_exposure_us*vt/(ll*1000000ULL);
        for(int i=0;i<2;i++){
            setup_out(out,9+i,50,1,50,ll,vt,0,0,0);
            talkman_windows_aec_native(ctx,57,NULL,out,1);
            assert(cap<held && get32(out,8)==cap);
            assert(fabs(cap*get_float(out,4)-held*2.)<.01);
            assert(get32(out,0x30)==(unsigned)(50*get_float(out,4)+.5));
        }
        // A new clock changes line time. Relaxing FPS must restore the target.
        fps[2]=15*256;
        talkman_windows_aec_native(ctx,16,fps,NULL,1);
        unsigned vt2=front?168000000:360000000;
        put32(ctx,0x43ac,vt2);put32(ctx,0x4398,front?2037:4200);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        assert(fabs(get32(out,8)*(double)get_float(out,4)*vt/vt2-held*2.)<.01);
        put32(ctx,0x43ac,vt);put32(ctx,0x4398,fl);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        assert(get32(out,8)==held && get_float(out,4)==2.f);
        // No combination fits at the sensor gain ceiling. Saturate safely.
        put32(ctx,0x4808,0);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        seed_windows_reply(s,12,60000,front?4096:2048,front?256:4057,1000,1,now_us());
        s->result.factory_base_iso=front?110:80;s->result.profile=front;
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        put32(ctx,0x4808,1);fps[2]=30*256;
        talkman_windows_aec_native(ctx,16,fps,NULL,1);
        setup_out(out,13,50,1,50,ll,vt,0,0,0);
        talkman_windows_aec_native(ctx,57,NULL,out,1);
        assert(get32(out,8)==cap && get_float(out,4)==s->limits.max_total_q8/256.f);
    }
    put32(ctx,0x4808,0);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    assert(!s->have && !s->pending && !s->applied);
    seed_windows_reply(s,7,s->limits.max_exposure_us,256,256,front?110:80,1,now_us());
    s->result.factory_base_iso=front?110:80;s->result.profile=front;
    setup_out(out,8,50,1,50,ll,vt,0,0,0);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    if (video) assert(get32(out,8) <= (uint64_t)s->limits.max_exposure_us*vt/(ll*1000000ULL));
    talkman_windows_aec_stream_v1(front,start,0x10000,1);
    talkman_windows_aec_submit_v2(front,start,9,0,0,&prog,&bg,hist);
    assert(s->pending && !s->queued.video && !s->queued.locked && !s->queued.awb_locked);
    seed_windows_reply(s,9,10000,384,256,front?165:120,1,now_us());
    s->result.factory_base_iso=front?110:80;s->result.profile=front;
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    put32(ctx,0x4808,1);
    talkman_windows_aec_native(ctx,57,NULL,out,1);
    assert(s->applied);
    talkman_windows_aec_stream_v1(front,start,0x10000,2);
    assert(!s->active && !s->pending && s->applied==(int)locks);
    talkman_windows_aec_stream_v1(front,start,0x10000,1);
    static uint8_t other[sizeof(ctx)];
    memcpy(other,ctx,sizeof(ctx));
    setup_out(out,10,50,1,50,ll,vt,0,0,0);
    talkman_windows_aec_native(other,57,NULL,out,1);
    assert(!s->applied && get32(out,8)==50);
    talkman_windows_aec_close(other);
    talkman_windows_aec_close(ctx);
}

int main(void)
{
    extra_property=props;
    pthread_once(&once,ready_stub);
    for(video=0;video<=1;video++)
        for(locks=0;locks<=1;locks++)
            for(unsigned front=0;front<=1;front++)check(front);
    puts("PASS both profiles x four switch combinations, FPS/clock hold, gain ceiling, queue, unlock, stop");
}
