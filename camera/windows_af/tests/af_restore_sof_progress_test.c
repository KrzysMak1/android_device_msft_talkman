/* Neutral scalar lifecycle/serial-delivery checks only. No AF math or worker. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "af_restore_sof_progress.h"

#define OLD_LIMIT 120u
static unsigned checks;
static void eq(int actual,int wanted){assert(actual==wanted);++checks;}

static void check_delivery(struct af_restore_sof_progress *p,uint32_t frame,
                          uint32_t *last,uint32_t *count){
    /* Independent unsigned serial oracle: only nonzero delta in the lower
     * half-range counts; zero frame is not a real delivery boundary. */
    const uint32_t delta=frame-*last;
    if(frame&&delta&&delta<UINT32_C(0x80000000)){*last=frame;++*count;}
    eq(af_restore_sof_advance(p,frame,OLD_LIMIT),*count>OLD_LIMIT);
    eq(p->last_sof==*last,1);
    eq(p->without_process==*count,1);
}

static void reset(struct af_restore_sof_progress *p,uint32_t frame,
                  uint32_t *last,uint32_t *count){
    af_restore_sof_reset(p,frame);*last=frame;*count=0;
    eq(p->last_sof==frame && p->without_process==0,1);
}

int main(void){
    struct af_restore_sof_progress p;
    uint32_t last,count;
    reset(&p,100,&last,&count);
    for(uint32_t n=101;n<=220;++n){
        check_delivery(&p,n,&last,&count);
        check_delivery(&p,n,&last,&count);                     /* duplicate */
        check_delivery(&p,n-1,&last,&count);                   /* old */
        check_delivery(&p,n+UINT32_C(0x80000000),&last,&count); /* ambiguous */
        check_delivery(&p,0,&last,&count);                     /* not a SOF */
    }
    eq(count==120,1);check_delivery(&p,221,&last,&count);eq(count==121,1);
    /* Actual native process/known restore/sensor lifecycle means reset.
     * Intermittent real callbacks never add to the separate old counter. */
    for(unsigned interval=1;interval<=120;++interval){
        reset(&p,1000,&last,&count);
        unsigned old_process=0;
        for(uint32_t n=1001;n<=1400;++n){
            check_delivery(&p,n,&last,&count);eq(count<=120,1);
            if((n-1000)%interval==0){++old_process;reset(&p,n,&last,&count);}
        }
        eq(old_process==400/interval,1);
    }
    /* Gaps count one delivered callback, not frame-number difference. */
    reset(&p,10,&last,&count);check_delivery(&p,10000000,&last,&count);eq(count==1,1);
    reset(&p,UINT32_MAX-60u,&last,&count);
    for(uint32_t n=UINT32_MAX-59u;n!=62u;++n)check_delivery(&p,n,&last,&count);
    eq(count==121,1); /* frame 0 skipped across uint32 wrap */
    /* Real reset anchors the next delivery; backward unexplained ids do not
     * manufacture an epoch or an advancing SOF. */
    reset(&p,1000000,&last,&count);check_delivery(&p,1,&last,&count);eq(count==0,1);
    reset(&p,1,&last,&count);check_delivery(&p,2,&last,&count);eq(count==1,1);
    /* Deterministic independent serial oracle and resets; no timing API. */
    uint32_t seed=UINT32_C(0xa6c0b21d);
    reset(&p,42,&last,&count);
    for(unsigned i=0;i<100000;++i){
        seed=seed*UINT32_C(1664525)+UINT32_C(1013904223);
        if(count>OLD_LIMIT || i%37==0)reset(&p,seed,&last,&count);
        else check_delivery(&p,seed,&last,&count);
    }
    printf("actual pure SOF progress PASS: %u checks\n",checks);
    return 0;
}
