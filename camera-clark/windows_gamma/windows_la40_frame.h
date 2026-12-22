#ifndef TALKMAN_WINDOWS_LA40_FRAME_H
#define TALKMAN_WINDOWS_LA40_FRAME_H
#include "windows_la40_pack.h"
#include <sys/system_properties.h>
#include <sys/stat.h>
#include <pthread.h>

#define RE16_FRAME_LA_PROP "persist.vendor.camera.talkman.re16.la40frame"
static inline int re16_frame_la_on(void)
{
    char v[PROP_VALUE_MAX]={0};
    return __system_property_get(RE16_FRAME_LA_PROP,v)==1 && v[0]=='1';
}

/* The event thread and the batch issuer may use different open FDs for
 * the same VFE. Do not mix PIX epochs across VFE devices. */
struct re16_pix_stamp { uint64_t device,inode,us; uint32_t sof; };
static pthread_mutex_t re16_pix_lock=PTHREAD_MUTEX_INITIALIZER;
static struct re16_pix_stamp re16_pix_slots[4];

static inline int re16_pix_stamp(int fd, uint32_t sof, uint64_t us,
                                struct re16_pix_stamp *out)
{
    struct stat st;
    if (fstat(fd,&st) || !S_ISCHR(st.st_mode)) return 0;
    int ok=0;
    pthread_mutex_lock(&re16_pix_lock);
    struct re16_pix_stamp *p=re16_pix_slots;
    for (unsigned i=0;i<4;i++) {
        struct re16_pix_stamp *s=&re16_pix_slots[i];
        if (s->us && s->device==st.st_rdev && s->inode==st.st_ino) {
            p=s;
            if (out && us>=s->us && us-s->us<=250000u) { *out=*s; ok=1; }
            break;
        }
        if (s->us<p->us) p=s;
    }
    if (!out && sof && us>p->us) {
        *p=(struct re16_pix_stamp){st.st_rdev,st.st_ino,us,sof};
        ok=1;
    }
    pthread_mutex_unlock(&re16_pix_lock);
    return ok;
}
#endif
