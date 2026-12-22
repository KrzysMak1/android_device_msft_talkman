/* One private child per still. Reuse the port's vetted ARM image loader,
 * original BG normalizers/AWB and full-resolution LSC core without touching
 * any preview process or its temporal state. */
#include "arc_raw_stats.h"
#define TALKMAN_LSC_EMBEDDED
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../windows_lsc/full_wb_worker.c"
#include "../windows_awb/original_awb_engine.h"
#pragma clang diagnostic pop
#undef TALKMAN_LSC_EMBEDDED

static __attribute__((noinline)) int arc_compute_lsc(unsigned camera,const uint32_t *h,
                                                     const uint16_t *pixels,float *grid)
{
    if(!arc_raw_valid(camera,h))return 1;
    front_mode=camera;
    if(initialize_math("/vendor/etc/camera/windows-iq-mapped.bin",
            camera?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc",
            camera?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":
                   "/data/vendor/camera/windows-owner-parsed-nvm.bin"))return 2;
    struct linear_request gains={LINEAR_MAGIC,1,h[12],h[13],0};
    struct linear_reply linear={0};
    if(calculate_linear(&gains,&linear))return 3;
    struct talkman_awb_request *q=malloc(sizeof(*q));
    if(!q||!arc_bg(camera,h,pixels,linear.black,q))return 4;
    q->gain_cap_q8=talkman_wb_cap(0);
    q->windows_mode=arc_lsc_preset(camera,h);
    if(q->windows_mode)
        LOG("RE16_ARC_LSC_WB camera=%u raw_ns=%llu mode=%u",camera,
            (unsigned long long)h[11]<<32|h[10],q->windows_mode);
    struct original_awb_engine engine={.startup_no_iir=1};
    struct talkman_awb_reply wb={0};
    if(original_awb_construct(&engine)||original_awb_frame(&engine,q,&wb))return 5;
    uint32_t cct,mode,lux_bits;
    float lux;
    memcpy(&cct,wb.original_output+24,4);
    memcpy(&mode,wb.original_output+0x40,4);
    memcpy(&lux_bits,wb.original_output+0x48,4);
    memcpy(&lux,&lux_bits,4);
    /* 458f10 -> 49f978 -> 4d5420. Cold history, no auxiliary
     * illuminant scores. This private core cannot smooth across stills. */
    struct lsc_request request={LSC_TEMPORAL_META_MAGIC,1,cct,lux_bits,(h[12]*h[13])>>8};
    struct lsc_reply result={0};
    if(calculate_full_lsc(&request,&result,1,mode))return 6;
    if(!arc_grid_pack(camera,result.gains,grid))return 7;
    LOG("RE16_ARC_RAW_LSC camera=%u raw_ns=%llu cct=%u lux=%.3f gainQ8=%u strength=%.5f grid=%08x",
        camera,(unsigned long long)h[11]<<32|h[10],cct,(double)lux,request.gain_q8,
        (double)result.strength,fnv(grid,sizeof(result.gains)));
    return 0;
}

static int arc_raw_lsc_fd(int packet,unsigned camera)
{
    uint32_t h[14];
    if(pread(packet,h,sizeof h,0)!=sizeof h || !arc_raw_valid(camera,h))return -1;
    int fd=memfd_create("arc-qccamcore-lsc",MFD_CLOEXEC);
    if(fd<0)return -1;
    const uint64_t start=now_ms();
    pid_t pid=fork();
    if(pid==0){
        float grid[TALKMAN_ARC_LSC_FLOATS];
        void *p=mmap(NULL,sizeof h+h[9],PROT_READ,MAP_PRIVATE,packet,0);
        if(p==MAP_FAILED)_exit(8);
        const uint16_t *pixels=(const uint16_t *)((uint8_t *)p+sizeof h);
        int rc=arc_compute_lsc(camera,h,pixels,grid);
        if(!rc && write(fd,grid,sizeof grid)!=sizeof grid)rc=9;
        _exit(rc);
    }
    int status=0;
    struct arc_wait_stats stats={0};
    int rc=pid<0?10:arc_wait(pid,start,2000,&status,ARCFAST_ON,&stats);
    if(!rc)rc=WIFEXITED(status)?WEXITSTATUS(status):11;
    LOG("RE16_ARC_RAW_GRID camera=%u raw_ns=%llu rc=%d elapsed_ms=%llu",camera,
        (unsigned long long)h[11]<<32|h[10],rc,(unsigned long long)(now_ms()-start));
    if(rc){close(fd);return -1;}
    return fd;
}
