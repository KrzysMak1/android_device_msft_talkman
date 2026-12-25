/* Actual pure donor mapping/validation helper on synthetic metadata only. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "../touch_roi.h"

static void parse_checks(void){
    const int32_t values[]={-1,0,1,16,16384,16385,INT32_MAX,INT32_MIN};
    unsigned cases=0;
    for(unsigned flags=0;flags<2;++flags)
     for(size_t a=0;a<8;++a)for(size_t b=0;b<8;++b)
      for(size_t c=0;c<8;++c)for(size_t d=0;d<8;++d)for(size_t e=0;e<8;++e){
        uint8_t bytes[0x65]={0};uint8_t *input=bytes+1; /* deliberately unaligned */
        const int32_t rect[]={values[a],values[b],values[c],values[d]};
        struct talkman_touch_roi roi={1,2,3,4};
        input[8]=flags;memcpy(input+0xc,rect,sizeof(rect));memcpy(input+0x60,values+e,4);
        talkman_touch_parse(input,&roi);
        const int expected=flags&&values[e]>0&&values[a]>=0&&values[a]<=16384&&
          values[b]>=0&&values[b]<=16384&&values[c]>0&&values[c]<=16384&&values[d]>0&&values[d]<=16384;
        if(expected){assert(roi.left==(uint32_t)values[a]);assert(roi.top==(uint32_t)values[b]);
          assert(roi.width==(uint32_t)values[c]);assert(roi.height==(uint32_t)values[d]);}
        else assert(!roi.left&&!roi.top&&!roi.width&&!roi.height);
        ++cases;
      }
    struct talkman_touch_roi roi={1,2,3,4};talkman_touch_parse(NULL,&roi);
    assert(!roi.left&&!roi.top&&!roi.width&&!roi.height);
    printf("parse: %u actual helper cases plus null\n",cases);
}
static void edge_checks(void){
    const uint32_t values[]={0,1,2,16,32,63,64,127,128,255,256,512,8192,16384};
    const uint32_t grid_offsets[]={0,16,127,8192};
    unsigned cases=0;
    for(size_t x=0;x<4;++x)for(size_t y=0;y<4;++y)
     for(size_t i=0;i<14;++i)for(size_t j=0;j<14;++j)
      for(size_t k=0;k<14;++k)for(size_t l=0;l<14;++l){
        struct talkman_awb_grid g={0};g.h=64;g.v=48;g.region_w=2;g.region_h=2;
        g.offset_x=grid_offsets[x];g.offset_y=grid_offsets[y];
        struct talkman_touch_roi r={values[i],values[j],values[k],values[l]};
        uint16_t edges[4]={65535,65535,65535,65535};
        const uint32_t max_x=g.offset_x+128, max_y=g.offset_y+96;
        const uint32_t lft=r.left>g.offset_x?r.left:g.offset_x, top=r.top>g.offset_y?r.top:g.offset_y;
        const uint32_t end_x=r.left+r.width<max_x?r.left+r.width:max_x;
        const uint32_t end_y=r.top+r.height<max_y?r.top+r.height:max_y;
        const int expected=r.width&&r.height&&end_x>lft&&end_y>top;
        assert(talkman_touch_edges(&r,&g,edges)==expected);
        if(expected){assert(edges[0]==lft-g.offset_x&&edges[1]==top-g.offset_y);
          assert(edges[2]==end_x-g.offset_x&&edges[3]==end_y-g.offset_y);
          struct talkman_windows_face_roi troi;assert(talkman_touch_troi(&g,edges,&troi));
          assert(troi.type==0&&troi.weight==0&&troi.left>=0&&troi.top>=0&&troi.width>0&&troi.height>0);}
        else assert(!talkman_touch_present(edges));
        ++cases;
      }
    struct talkman_awb_grid bad={0};struct talkman_touch_roi r={1,1,16,16};uint16_t edges[4]={1,2,3,4};
    assert(!talkman_touch_edges(&r,&bad,edges)&&!talkman_touch_present(edges));
    printf("edges: %u actual helper clipping cases plus invalid grid\n",cases);
}
static void gate_checks(void){
    unsigned cases=0;
    const int lens[]={-1,0,1,2,92};
    const char chars[]={0,'0','1','2','x'};
    for(size_t a=0;a<5;++a)for(size_t b=0;b<5;++b)
     for(size_t c=0;c<5;++c)for(size_t d=0;d<5;++d){
        int expected=lens[a]==1&&chars[b]=='1'&&lens[c]==1&&chars[d]=='0';
        assert(talkman_touch_gate(lens[a],chars[b],lens[c],chars[d])==expected);++cases;
     }
    printf("gate: %u actual pure flag cases\n",cases);
}
static void wire_and_invalid_edges(void){
    struct talkman_aec_request old={0};
    struct talkman_aec_touch_request extended={0};
    old.magic=TALKMAN_AEC_MAGIC;old.version=TALKMAN_AEC_FACE_VERSION;
    old.reserved[0]=0x12345678;old.reserved[1]=0x9abcdef0;
    old.tail_reserved=1000;old.epoch=1234;
    memcpy(&extended.base,&old,sizeof(old));
    extended.edges[0]=1;extended.edges[1]=2;extended.edges[2]=3;extended.edges[3]=4;
    assert((const uint8_t *)extended.edges-(const uint8_t *)&extended==128760);
    assert(!memcmp(&extended.base,&old,sizeof(old)));
    extended.base.version=TALKMAN_AEC_TOUCH_VERSION;
    assert(extended.base.reserved[0]==old.reserved[0]&&extended.base.reserved[1]==old.reserved[1]);
    extended.base.version=old.version;
    assert(!memcmp(&extended.base,&old,sizeof(old)));
    struct talkman_awb_grid g={0};g.h=64;g.v=48;g.region_w=2;g.region_h=2;
    const uint16_t values[]={0,1,2,95,96,97,128,129,65535};unsigned cases=0;
    for(size_t a=0;a<9;++a)for(size_t b=0;b<9;++b)
     for(size_t c=0;c<9;++c)for(size_t d=0;d<9;++d){
        uint16_t edges[]={values[a],values[b],values[c],values[d]};
        struct talkman_windows_face_roi result;memset(&result,0x5a,sizeof(result));
        const int expected=edges[0]<edges[2]&&edges[1]<edges[3]&&edges[2]<=128&&edges[3]<=96;
        assert(talkman_touch_troi(&g,edges,&result)==expected);
        if(!expected){const struct talkman_windows_face_roi zero={0};assert(!memcmp(&result,&zero,sizeof(zero)));}
        else assert(result.type==0&&result.weight==0&&result.width>0&&result.height>0);
        ++cases;
     }
    printf("wire: old prefix/face reserve retained; %u actual TROI edge-validation cases\n",cases);
}
int main(void){
    parse_checks();edge_checks();gate_checks();wire_and_invalid_edges();return 0;
}
