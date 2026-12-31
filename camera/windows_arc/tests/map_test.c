/* Production HAL map cache and memfd, no camera or calibration input. */
#define _GNU_SOURCE
#include <assert.h>
#include <sys/mman.h>
#include <unistd.h>
#include "mfd.inc"
#include "../talkman_arc_hal_lsc.inc"

int main(void)
{
    uint64_t header[7]={0};
    header[5]=99887766;
    int packet=mfd_with("synthetic",header,sizeof(header));
    assert(packet>=0);
    hal_maps[0].raw_ns=header[5]+1;
    dng_rggb[0]=1;
    assert(find_dng_lsc(packet)<0);
    hal_maps[0].raw_ns=header[5];
    hal_maps[0].camera=1;
    assert(find_dng_lsc(packet)<0);
    hal_maps[0].camera=0;
    dng_rggb[0]=0;
    assert(find_dng_lsc(packet)<0);
    dng_rggb[0]=1;
    for(unsigned i=0;i<TALKMAN_ARC_LSC_FLOATS;++i)hal_maps[0].gains[i]=1+i/1024.f;
    int fd=find_dng_lsc(packet);
    struct talkman_arc_hal_lsc readback;
    assert(fd>=0&&pread(fd,&readback,sizeof(readback),0)==sizeof(readback));
    assert(!memcmp(&readback,hal_maps,sizeof(readback)));
    close(fd);
    hal_maps[1]=hal_maps[0];
    assert(find_dng_lsc(packet)<0);
    close(packet);
    puts("PASS HAL map exact timestamp, camera, layout, duplicate rejection and memfd bytes");
}
