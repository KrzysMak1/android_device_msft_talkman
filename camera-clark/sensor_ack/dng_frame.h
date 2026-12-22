#ifndef TALKMAN_DNG_FRAME_H
#define TALKMAN_DNG_FRAME_H
#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#define DNG_FRAME_PROP "persist.vendor.camera.talkman.re16.dngregs"
#define DNG_FRAME_SLOTS 32u
/* Same little-endian ABI on the two ARM processes. One writer, torn reads
 * fail checksum. Never search for the nearest timestamp or frame number. */
struct dng_frame {
    uint64_t epoch_us, since_us, first_us;
    uint32_t camera, frame, generation, sequence, code, digital, lines, checksum;
};
struct dng_sequence {
    uint64_t since_us, first_us, last_us;
    uint32_t generation, frame, count;
};
static inline const char *dng_frame_path(unsigned camera) {
    return camera ? "/data/vendor/camera/dng-pix-front.bin" :
                    "/data/vendor/camera/dng-pix-rear.bin";
}
static inline uint32_t dng_checksum(const struct dng_frame *f) {
    const unsigned char *p=(const unsigned char *)f;
    uint32_t hash=2166136261u;
    for(size_t i=0;i<offsetof(struct dng_frame,checksum);i++) hash=(hash^p[i])*16777619u;
    return hash;
}
/* NIE 1:1 z Windows. Require the exact same AG/DG throughout at least
 * four consecutive PIX events. No inference at an exposure transition. */
static inline int dng_observe(struct dng_sequence *s,struct dng_frame *out,
        unsigned camera,unsigned frame,uint64_t epoch,uint64_t since,
        unsigned generation,unsigned sequence,unsigned code,unsigned dg,unsigned lines) {
    if(!since || since>=epoch || !frame || !generation || !sequence) {s->count=0;return 0;}
    if(!s->count || s->generation!=generation || s->since_us!=since ||
            s->frame+1!=frame || epoch<=s->last_us) {
        s->first_us=epoch;
        s->count=0;
    }
    s->frame=frame; s->generation=generation; s->since_us=since; s->last_us=epoch;
    if(s->count<4) ++s->count;
    if(s->count<4) return 0;
    const struct dng_frame sample={epoch,since,s->first_us,camera,frame,generation,sequence,
                                   code,dg,lines,0};
    *out=sample;
    out->checksum=dng_checksum(out);
    return 1;
}
static inline int dng_match(const struct dng_frame *f,unsigned camera,unsigned frame,
        uint64_t raw_ns,uint64_t et_ns,unsigned *ag,unsigned *dg) {
    if(f->checksum!=dng_checksum(f) || camera>1 || f->camera!=camera || !frame ||
       f->frame!=frame || !f->generation || !f->sequence || !f->since_us ||
       f->since_us>=f->first_us || f->first_us>=f->epoch_us ||
       f->epoch_us>UINT64_MAX/1000 || f->first_us*1000>=raw_ns ||
       !et_ns || et_ns>2000000000ULL || raw_ns>=f->epoch_us*1000 ||
       f->epoch_us*1000-raw_ns<=et_ns || !f->lines || f->lines>65535 ||
       f->digital<256 || f->digital>(camera?511u:4057u) ||
       (camera?(f->code>224 || (f->code&15)):f->code>448)) return 0;
    /* Clark 17cc8 -> 1dec2. These are active width / output clock,
     * distinct from integration timing LL / VT. Reject unknown modes. */
    uint64_t row=f->epoch_us*1000-raw_ns-et_ns;
    unsigned vt=camera?(row==15428?168000000:row==25961?99840000:0):
                       (row==8906?600000000:0);
    if(!vt) return 0;
    uint64_t step=(camera?2750ULL:6024ULL)*1000000000;
    uint64_t expected=step*f->lines, actual=et_ns*vt;
    if((actual>expected?actual-expected:expected-actual)>=step) return 0;
    unsigned scale=camera?256:512, divisor=scale-f->code;
    *ag=camera?65536u/divisor:(131072u+divisor/2)/divisor;
    *dg=f->digital;
    return 1;
}
static inline int dng_read_frame(unsigned camera,unsigned frame,uint64_t raw_ns,
        uint64_t et_ns,unsigned *ag,unsigned *dg) {
    int fd=open(dng_frame_path(camera),O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0) return 0;
    struct stat st;
    struct dng_frame f;
    int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) &&
        pread(fd,&f,sizeof(f),(frame%DNG_FRAME_SLOTS)*sizeof(f))==(ssize_t)sizeof(f);
    close(fd);
    return ok && dng_match(&f,camera,frame,raw_ns,et_ns,ag,dg);
}
#endif
