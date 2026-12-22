#ifndef TALKMAN_FLASH_AWB_H
#define TALKMAN_FLASH_AWB_H
#include "awb_protocol.h"
#include <stdio.h>
#include <string.h>

/* Same SOCK_SEQPACKET size. AUTO only: kelvin = RG | BG<<8, reserved = OFF frame. */
#define TALKMAN_AWB_FLASH_VERSION 5u
#define FLASH_AWB_PROP "persist.vendor.camera.talkman.re16.flashawb"
#define HILL_ROOT "/sys/module/msm_flash/parameters/hill_win_"
#define FLASH_REF_US 1000000u

static inline int flash_allowed(int enabled,int profile,int mode,int lock,int manual)
{
 return enabled && !profile && !mode && !lock && !manual;
}

static inline int flash_valid(const struct talkman_awb_request *q,uint32_t ref,int front)
{
 return q->version==TALKMAN_AWB_FLASH_VERSION && !front && !q->windows_mode &&
        ref && q->reserved==ref && (int32_t)(q->frame-ref)>0 &&
        (q->kelvin&255) && (q->kelvin>>8) && q->kelvin<=65535;
}

static inline int flash_pack(struct talkman_awb_request *q,uint32_t ref,const char *mix)
{
 unsigned r,b;
 char extra;
 if(sscanf(mix,"%u %u %c",&r,&b,&extra)!=2 || !r || !b || r>255 || b>255)return 0;
 q->version=TALKMAN_AWB_FLASH_VERSION;
 q->kelvin=r|(b<<8);
 q->reserved=ref;
 return flash_valid(q,ref,0);
}

static inline int flash_echo(unsigned impact,unsigned r,unsigned b,unsigned skip,unsigned rg,unsigned bg)
{
 return !skip && impact>0 && impact<=256 && r==rg && b==bg;
}

/* E7 updates last_row before I2C, fired only on success. Mode 6 counts
 * preflashes too and cannot identify the main pulse. */
struct hill_event { unsigned crc,fired,denied;int row,n; };
static inline int hill_parse(const char *s,struct hill_event *e)
{
 int mode,stage,n,state,row;
 unsigned table,crc,fired,denied;
 const char *p=strstr(s," fired=");
 if(!p || sscanf(s,"mode=%d stage=%d table_n=%d table_nvm=%8x nvm_state=%d nvm_crc=%8x",
    &mode,&stage,&n,&table,&state,&crc)!=6 || mode!=2 || stage!=2 ||
    n<1 || n>220 || state!=1 || table!=crc ||
    sscanf(p," fired=%u denied=%u last_row=%d",&fired,&denied,&row)!=3 ||
    row< -1 || row>=n)return 0;
 *e=(struct hill_event){crc,fired,denied,row,n};
 return 1;
}
static inline int hill_new(const struct hill_event *a,const struct hill_event *b)
{
 return a->crc==b->crc && a->n==b->n && b->row>=0 &&
        b->fired && b->fired==a->fired+1 && b->denied==a->denied;
}
#endif
