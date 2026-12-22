/* Host test of the TLV parsing and the boot retry loop. */
#define main uim_main
#include "../talkman_uim_activate.c"
#undef main
#include <assert.h>

int main(void){
    /* NAS 0x5c: result OK + active subscription mask. */
    const uint8_t nas[]={2,4,0,0,0,0,0, 0x15,8,0,1,0,0,0,0,0,0,0};
    uint64_t mask=9;
    assert(active_mask(nas,sizeof(nas),&mask)==0&&mask==1);
    assert(active_mask(nas,7,&mask)==53);          /* mask TLV missing */
    assert(active_mask(nas,sizeof(nas)-1,&mask)==50); /* truncated */

    /* UIM Get Card Status: one present card with one USIM application. */
    const uint8_t card[]={2,4,0,0,0,0,0, 0x10,31,0,
        0xff,0xff, 0xff,0xff, 0xff,0xff, 0,0, 1,
        1,0,0,0,0,1,
        2,4,2,0,0,0,2, 0xa0,0x00, 0,2,3,10,0,0,0};
    assert(parse(card,sizeof(card))==0);
    assert(gw==0xffff&&slot==1&&appindex==0&&aidlen==2&&aid[0]==0xa0);
    assert(parse(card,sizeof(card)-1)!=0||aidlen==0);

    /* The parent returns 1 when every attempt fails and 0 on success. */
    int r=retry_boot(3,60,0);
    if(r<0)_exit(1);
    assert(r==1);
    r=retry_boot(3,60,0);
    if(r<0)_exit(0);
    assert(r==0);
    assert(retry_boot(3,0,0)==1);                   /* time limit */
    puts("uim_test: OK");
    return 0;
}
