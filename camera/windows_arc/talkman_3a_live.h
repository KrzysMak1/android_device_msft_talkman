/* Live original-Windows 3A inputs for the ARC still path (R02).
 * Written by the original-AWB bridge in mm-qcamera-daemon each time an original
 * AWB result is really forwarded to the ISP: the complete 113-byte original
 * adapter output (consumed by the original kernel full-WB converter 48efa4) and
 * the original gamma byte curve for the same source statistics (kernel 48f41c).
 * Read by talkman-icarosd for the original Icaros Write_Results3A_AWB.
 * Seqlock: seq odd while writing. One 512-byte slot per profile (0 rear, 1 front). */
#ifndef TALKMAN_3A_LIVE_H
#define TALKMAN_3A_LIVE_H
#include <stdint.h>
#include "../talkman_frameboard.h"
#define TALKMAN_3A_LIVE_PATH "/data/vendor/camera/windows-3a-live.bin"
#define TALKMAN_3A_LIVE_MAGIC 0x4c413354u /* "T3AL" */
struct talkman_3a_live {
    uint32_t seq, magic, version, profile, frame, sequence, cct, gamma_valid;
    uint32_t gains_q8[3], reserved;
    uint64_t time_us;               /* CLOCK_MONOTONIC when forwarded */
    uint8_t compact[113], pad[3];   /* original adapter output incl. skip byte */
    uint8_t gamma[256];             /* original mono gamma byte curve */
};
_Static_assert(sizeof(struct talkman_3a_live) <= 512, "3A live slot");

/* NOT 1:1 with Windows. Both transports feed the same ARC profile/age checks. */
static inline int talkman_3a_snapshot(uint32_t camera,struct talkman_3a_live *out){
 if(camera>1)return 1;
 int live=fb_read(camera,FB_AWB,FB_LATEST,0,0,out,sizeof(*out));
 if(live>=0)return !live;
 int fd=open(TALKMAN_3A_LIVE_PATH,O_RDONLY|O_CLOEXEC);if(fd<0)return 1;
 struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size!=1024){close(fd);return 2;}
 void *m=mmap(NULL,1024,PROT_READ,MAP_SHARED,fd,0);close(fd);if(m==MAP_FAILED)return 2;
 const struct talkman_3a_live *l=(const struct talkman_3a_live *)((const uint8_t *)m+512*camera);int rc=3;
 for(int i=0;i<20&&rc;i++){
  uint32_t a=__atomic_load_n(&l->seq,__ATOMIC_ACQUIRE);if(a&1){usleep(200);continue;}
  memcpy(out,l,sizeof(*out));__atomic_thread_fence(__ATOMIC_ACQUIRE);
  if(__atomic_load_n(&l->seq,__ATOMIC_RELAXED)==a)rc=0;
 }
 munmap(m,1024);
 if(rc)return rc;
 return fb_legacy_current(camera,out->time_us)?0:5;
}
#endif
