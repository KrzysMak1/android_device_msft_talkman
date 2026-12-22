#ifndef TALKMAN_ORIGINAL_KELVIN_ENGINE_H
#define TALKMAN_ORIGINAL_KELVIN_ENGINE_H
/* Exact original mode6 gain calculation, independently compared with the
 * complete4977b8/4b9570 mode6 output and owner NVM for both modules.
 * Original4a8504 interpolates the calibrated chromatic response table;
 * original4ba768 normalizes/inverts it into physical RGB Q8 gains.
 * No Planckian approximation or donor-module gains. This stateless callback
 * does not replace the full per-frame WB result for CCM/LSC consumers. */
typedef uintptr_t (*kelvin_f2)(uintptr_t,uintptr_t);
static int original_kelvin_gains(const struct original_awb_engine *e,
 const struct talkman_kelvin_request *q,struct talkman_kelvin_reply *r){
 if(!e->adapter||q->magic!=TALKMAN_KELVIN_MAGIC||q->version!=1||q->kelvin<2000||q->kelvin>10000)return 1;
 uintptr_t ref=e->adapter+0x120;
 if(FN(kelvin_f2,0x4ba204)(ref,e->adapter+0x2e0))return 2;
 int count=*(const int8_t *)(ref+12);
 uintptr_t points=*(const uintptr_t *)ref,correction=*(const uintptr_t *)(ref+8);
 if(count<2||count>28||!points||!correction)return 2;
 int16_t response[2]={256,256},extra[2]={0},gains[3]={0};
 FN(f6,0x4a8504)(points,correction,(uintptr_t)count,q->kelvin,(uintptr_t)response,(uintptr_t)extra);
 FN(f6,0x4ba768)((uintptr_t)response[0],(uintptr_t)response[1],0,(uintptr_t)(gains+0),(uintptr_t)(gains+1),(uintptr_t)(gains+2));
 for(unsigned c=0;c<3;++c)if(gains[c]<256||gains[c]>4096)return 3;
 for(unsigned c=0;c<3;++c)r->gains_q8[c]=(uint32_t)gains[c];r->kelvin=q->kelvin;return 0;
}
#endif
