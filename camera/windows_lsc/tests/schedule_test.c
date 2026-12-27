/* SPDX-License-Identifier: Apache-2.0 */
/* Compile the live ISP adapter and client. Only the worker socket is synthetic. */
#define _GNU_SOURCE
#include <assert.h>
#include <sys/socket.h>
#include <string.h>
#include <stdio.h>
#include "../lsc_protocol.h"

static struct lsc_temporal_request sent;
static unsigned sends;
static int reject_meta;

static ssize_t test_send(int fd,const void *data,size_t bytes,int flags)
{
 (void)flags;
 assert(fd==17&&bytes==sizeof(sent));
 memcpy(&sent,data,bytes);
 ++sends;
 return bytes;
}
static ssize_t test_recv(int fd,void *data,size_t bytes,int flags)
{
 (void)flags;
 assert(fd==17&&bytes==sizeof(struct lsc_reply));
 struct lsc_reply *r=data;
 *r=(struct lsc_reply){.magic=sent.base.magic,.sequence=sent.base.sequence,
     .cct=sent.base.red_q8,.strength=(float)sends};
 for(unsigned i=0;i<4*221;++i)r->gains[i]=1;
 if(reject_meta&&r->magic==LSC_TEMPORAL_META_MAGIC)r->gains[0]=0;
 return bytes;
}
#define send test_send
#define recv test_recv
#include "../lsc_client.c"
#undef send
#undef recv
#include "../lsc_isp_bridge.c"

static const char *setting="";
int __system_property_get(const char *name,char *value)
{
 return sprintf(value,"%s",strcmp(name,"persist.vendor.camera.talkman.re16.lscsched")?"":setting);
}

static struct state s={.temporal_stream=1,.original_lux_frame=1,.awb_result_mode=5};
static struct lsc_request req={LSC_ORIGINAL_CCT_LUX_MAGIC,0,4100,0x42000000,256};
static int query(void)
{
 struct lsc_reply hw,meta;
 unsigned before=sends;
 int rc=temporal_pair(0,&s,&req,&hw,&meta);
 if(rc)return -1;
 assert(meta.strength==sends&&hw.strength==sends-1);
 assert(meta.cct==req.red_q8&&hw.cct==req.red_q8);
 return sends!=before;
}

int main(void)
{
 static _Alignas(8) uint8_t storage[0x3200],chroma[0x4200];
 /* Align the native pointer at Android's 32-bit offset +0x312c. */
 uint8_t *ctx=storage+4;
 talkman_lsc_register(ctx,chroma);
 assert(!slots[0].schedule);
 setting="10";
 talkman_lsc_register(ctx,chroma);
 assert(!slots[0].schedule);
 setting="1";
 talkman_lsc_register(ctx,chroma);
 assert(slots[0].schedule);
 descriptors[4]=17;
 assert(query()==1&&query()==1&&sent.awb_result_mode==5);
 s.schedule=slots[0].schedule;
 s.wb_epoch=1;
 int first=query();
 assert(first==1&&sent.awb_result_mode==0);
 printf("%d\n",first);
 assert(query()==0); /* A second ISP pack must not advance both IIR histories. */
 for(unsigned i=1;i<=70;++i){
  ++s.original_lux_frame;
  int ran=query();
  assert(ran==(i<6||i==26||i==47||i==68));
  printf("%d\n",ran);
 }
 ++req.red_q8;
 assert(query()==1);
 ++s.temporal_stream;
 assert(query()==1);
 ++s.wb_epoch;
 assert(query()==1);
 s.original_lux_frame--;
 assert(query()==1);
 ++s.original_lux_frame;
 reject_meta=1;
 assert(query()==-1);
 reject_meta=0;
 assert(query()==1);
 s.wb_epoch=0;
 assert(query()==1&&query()==1&&sent.awb_result_mode==5);
 puts("PASS legacy, duplicate, cadence, changes, failed pair and reset");
}
