#ifndef TALKMAN_FRONT_DNG_H
#define TALKMAN_FRONT_DNG_H
#include "talkman_dng_meta.h"
#define FRONT_DNG_PROP "persist.vendor.camera.talkman.re16.dngfront"
#define FRONT_LSC_PATH "/data/vendor/camera/dng-front-lsc.bin"
enum { FRONT_POINTS=33*25, FRONT_OP_BYTES=4+4*(92+4*FRONT_POINTS) };
struct front_lsc {
    uint64_t raw_ns;
    uint32_t bits[4][FRONT_POINTS];
    uint32_t checksum;
};
#define FRONT_LSC_SIZE (8+4*FRONT_POINTS*4+4)

/* The original Analyzer DNG fixture stores the four Kurre LSCA arrays
 * verbatim (IEEE bits, big endian). Never substitute the Camera2 input. */
static inline int front_lsc_extract(const char *path,uint64_t ts,struct front_lsc *out)
{
    FILE *f=fopen(path,"rb");
    if(!f)return 0;
    struct stat st;
    int ok=0;
    uint8_t *b=NULL;
    if(!ts||fstat(fileno(f),&st)||!S_ISREG(st.st_mode)||st.st_size<13200||st.st_size>4000000)goto done;
    size_t size=st.st_size;
    b=malloc(size);
    if(!b||fread(b,1,size,f)!=size)goto done;
    const char *names[]={"GainB","GainGb","GainGr","GainR"};
    out->raw_ns=ts;
    for(unsigned ch=0;ch<4;ch++){
        uint8_t key[12]={0x16,0x18,0x0d,0,0};
        size_t len=5+strlen(names[ch])+1;
        memcpy(key+5,names[ch],len-5);
        const uint8_t *p=memmem(b,size,key,len);
        if(!p)goto done;
        p+=len;
        size_t left=size-(p-b);
        if(left<52+4*FRONT_POINTS||memmem(p,left,key,len))goto done;
        for(unsigned j=0;j<13;j++)
            if(talkman_dngm_get32(p+j*4)!=((j==0||j==1||j==3)?FRONT_POINTS:1))goto done;
        for(unsigned j=0;j<FRONT_POINTS;j++){
            uint32_t bits=talkman_dngm_get32(p+52+4*j);
            float gain;
            memcpy(&gain,&bits,4);
            if(!(gain>0&&gain<=16))goto done;
            out->bits[ch][j]=bits;
        }
    }
    out->checksum=talkman_dngm_fnv((const uint8_t*)out,FRONT_LSC_SIZE-4);
    ok=1;
done:
    free(b);
    fclose(f);
    return ok;
}
static inline int front_lsc_publish(const char *path,uint64_t ts)
{
    struct front_lsc map;
    if(!front_lsc_extract(path,ts,&map))return 0;
    char tmp[]=FRONT_LSC_PATH ".XXXXXX";
    int fd=mkstemp(tmp);
    if(fd<0)return 0;
    int ok=write(fd,&map,FRONT_LSC_SIZE)==FRONT_LSC_SIZE;
    if(close(fd)||!ok||rename(tmp,FRONT_LSC_PATH)){unlink(tmp);return 0;}
    return 1;
}
static inline int front_lsc_load(uint64_t ts,struct front_lsc *map)
{
    int fd=open(FRONT_LSC_PATH,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return 0;
    struct stat st;
    int ok=!fstat(fd,&st)&&S_ISREG(st.st_mode)&&st.st_size==FRONT_LSC_SIZE&&
        read(fd,map,FRONT_LSC_SIZE)==FRONT_LSC_SIZE&&ts&&map->raw_ns==ts&&
        map->checksum==talkman_dngm_fnv((const uint8_t*)map,FRONT_LSC_SIZE-4);
    close(fd);
    return ok;
}
static inline void front_be32(uint8_t *p,uint32_t x)
{
    p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;
}
static inline void front_opcodes(const struct front_lsc *map,unsigned width,unsigned height,uint8_t *out)
{
    front_be32(out,4);
    for(unsigned i=0;i<4;i++){
        uint8_t *p=out+4+i*3392;
        uint32_t header[]={9,0x01030000,0,3376,i<2,i&1,height,width,0,1,2,2,25,33};
        for(unsigned j=0;j<14;j++)front_be32(p+4*j,header[j]);
        const double geometry[]={1.0/25,1.0/33,0,0};
        for(unsigned j=0;j<4;j++){
            uint64_t bits;
            memcpy(&bits,geometry+j,8);
            front_be32(p+56+8*j,bits>>32);
            front_be32(p+60+8*j,bits);
        }
        front_be32(p+88,1);
        for(unsigned j=0;j<FRONT_POINTS;j++)front_be32(p+92+4*j,map->bits[i][j]);
    }
}
#endif
