/* NOT 1:1 with Windows. Real file and board endpoints, separate processes.
 * Redirect only /data/vendor/camera platform paths into the runner's tempdir. */
#define _GNU_SOURCE
#define TALKMAN_DNG_META_WRITER
#include <assert.h>
#include <stdarg.h>
#include <sys/wait.h>
#include "../windows_arc/talkman_dng_meta.h"
#include "../windows_arc/talkman_arc_win1to1.h"
#include "../windows_arc/talkman_3a_live.h"
#include "../windows_aec/rear_still.h"
#include "../windows_aec/fnf_stats.h"
#include "../windows_aec/micopt_share.h"

#define arc_snapshot(l) talkman_3a_snapshot(0, l)
void awb_send(unsigned);
void still_send(const struct talkman_front_still *);
static int enabled;
int __system_property_get(const char *name, char *out)
{
    strcpy(out, enabled && !strcmp(name, FB_PROP) ? "1" : "");
    return strlen(out);
}
static const char *local(const char *p)
{
    const char prefix[] = "/data/vendor/camera/";
    return strncmp(p, prefix, sizeof(prefix)-1) ? p : p + sizeof(prefix)-1;
}
int __real_open(const char *, int, ...);
int __wrap_open(const char *p, int flags, ...)
{
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return __real_open(local(p), flags, mode);
}
int __real_rename(const char *, const char *);
int __wrap_rename(const char *a, const char *b) { return __real_rename(local(a), local(b)); }
int __real_unlink(const char *);
int __wrap_unlink(const char *p) { return __real_unlink(local(p)); }
static void send_byte(int fd) { assert(write(fd, "x", 1) == 1); }
static void receive(int fd) { char b; assert(read(fd, &b, 1) == 1); }
static void file_record(const char *p, const void *buf, size_t n, off_t off)
{
    int fd = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    assert(fd >= 0 && pwrite(fd, buf, n, off) == (ssize_t)n);
    close(fd);
}
static void produce(unsigned frame)
{
    struct talkman_front_still still = {.magic=TALKMAN_REAR_STILL_MAGIC, .version=1,
        .frame=frame, .limit_us=66000, .exposure_us=32000, .iso=100, .margin_us=500,
        .start_us=1000, .source_us=2000};
    struct arc_sof_ack_entry sof = {.magic=ARC_SOF_ACK_MAGIC, .latched_frame=frame,
        .ack_sof_frame=frame, .generation=1, .sequence=4, .analog_code=256,
        .digital_code=300, .coarse_lines=1000, .ack_us=2000, .epoch_us=3000};
    sof.checksum = arc_sof_ack_checksum(&sof);
    if (!fb_publish(0, FB_SOF, frame, 0, sof.epoch_us, &sof, sizeof(sof)))
        file_record(arc_sof_ack_path(0), &sof, sizeof(sof), (frame%32)*sizeof(sof));
    struct talkman_win_lsc_live lsc = {.magic=ARC_WIN_LSC_LIVE_MAGIC,
        .version=ARC_WIN_LSC_LIVE_VER, .frame=frame, .cct=5000, .gain_q8=256, .time_us=3000};
    for (unsigned i = 0; i < ARC_WIN_LSC_FLOATS; ++i) lsc.gains[i] = 1.25f;
    lsc.checksum = talkman_win_lsc_live_checksum(&lsc);
    if (!fb_publish(0, FB_LSC, frame, 0, 2000, &lsc, sizeof(lsc)))
        file_record("lsc", &lsc, sizeof(lsc), 0);
    awb_send(frame);
    still_send(&still);
    uint8_t lut[256] = {23};
    struct talkman_micopt_writer w = {0};
    assert(talkman_micopt_publish(&w, "lut", 0, frame, 3000, lut) == 1);
    assert(!talkman_micopt_publish(&w, "lut", 0, frame, 3001, lut));
    uint32_t seq = 0;
    struct talkman_fnf_tracker t = {.nf_us=2000, .f_us=3000, .nf_frame=frame-1, .f_frame=frame};
    assert(!talkman_fnf_publish("fnf", 0, &seq, &t));
}
static void check(unsigned frame)
{
    unsigned ag, dg;
    assert(arc_sof_ack_read(0, frame, 4000000, 10040000, &ag, &dg) && ag == 512 && dg == 300);
    assert(!arc_sof_ack_read(0, frame+32, 4000000, 10040000, &ag, &dg));
    assert(!arc_sof_ack_read(0, frame, 4000000, 11200000, &ag, &dg));
    struct talkman_win_lsc_live lsc;
    assert(talkman_win_lsc_live_read("lsc", 0, 2003000, 2000000, &lsc));
    assert(lsc.frame == frame && lsc.gains[883] == 1.25f);
    assert(!talkman_win_lsc_live_read("lsc", 0, 2003001, 2000000, &lsc));
    struct talkman_3a_live l;
    assert(!arc_snapshot(&l) && l.frame == frame && l.compact[0] == 45 && l.gamma[253] == 123);
    struct talkman_front_still s;
    assert(talkman_still_read(0, &s) && s.frame == frame);
    assert(talkman_still_sample_valid(&s, TALKMAN_REAR_STILL_MAGIC, 0, 66000, 1000, 252000, 0));
    assert(!talkman_still_sample_valid(&s, TALKMAN_REAR_STILL_MAGIC, 0, 66000, 1000, 252001, 0));
    struct talkman_micopt_file lut;
    assert(talkman_micopt_read("lut", 0, &lut) && lut.frame == frame && lut.lut[0] == 23);
    struct talkman_fnf_file f;
    assert(talkman_fnf_read("fnf", 0, &f) && f.f_frame == frame);
    assert(talkman_fnf_matches(&f, 4000, 2000, 3000));
}
int main(void)
{
    assert(sizeof(struct talkman_win_lsc_live) == FB_BYTES && sizeof(struct arc_sof_ack_entry) == 64);
    int a[2], b[2];
    assert(!pipe(a) && !pipe(b));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        close(a[1]); close(b[0]);
        produce(10);
        send_byte(b[1]); receive(a[0]);
        enabled = 1;
        produce(11);
        send_byte(b[1]); receive(a[0]);
        assert(fb_advertise(FB_DNG_READER));
        produce(12);
        send_byte(b[1]); receive(a[0]);
        struct talkman_dng_meta m, legacy;
        for (unsigned i = 1; i <= 21; ++i) {
            enabled = 0;
            int have = talkman_dngm_load("dng", 0, i, &legacy);
            enabled = 1;
            assert(talkman_dngm_load("dng", 0, i, &m) == have);
            if (have) assert(!memcmp(&legacy, &m, sizeof(m)));
        }
        assert(talkman_dngm_load("dng", 0, 20, &m) && m.black[0] == 90);
        assert(!talkman_dngm_load("dng", 0, 21, &m));
        assert(!talkman_dngm_load("missing", 1, 20, &m));
        still_send(&(struct talkman_front_still){0});
        send_byte(b[1]); receive(a[0]);
        /* The stream was replaced, the photo is still in the render queue. */
        assert(talkman_dngm_load("dng", 0, 20, &m) && m.black[0] == 90);
        send_byte(b[1]);
        _exit(0);
    }
    close(a[0]); close(b[1]);
    receive(b[0]);
    check(10);
    assert(access(FB_DIR "/v1", F_OK));
    enabled = 1;
    fb_stream(0, 1000);
    check(10); /* old producer */
    send_byte(a[1]); receive(b[0]);
    check(11);
    enabled = 0;
    struct talkman_3a_live l;
    assert(!arc_snapshot(&l) && l.frame == 11); /* old ARC still receives files */
    enabled = 1;
    assert(fb_advertise(FB_ARC_READER) && fb_advertise(FB_AEC_READER));
    for (unsigned i = 1; i <= 22; ++i) {
        struct talkman_dng_meta m = {.flags=TALKMAN_DNG_META_BLACK, .timestamp_ns=i>20?20:i,
                                     .black={i==22?1024:i==21?90:65}};
        assert(!talkman_dngm_publish_frame("dng", &m, i));
    }
    send_byte(a[1]); receive(b[0]);
    check(12);
    enabled = 0;
    assert(!arc_snapshot(&l) && l.frame == 11);
    struct talkman_front_still s;
    assert(talkman_still_read(0, &s) && s.frame == 10);
    enabled = 1;
    send_byte(a[1]); receive(b[0]);
    struct talkman_dng_meta m = {.flags=TALKMAN_DNG_META_BLACK, .timestamp_ns=12345};
    assert(!talkman_dngm_publish_frame("board-only", &m, 34) && access("board-only", F_OK));
    assert(!talkman_still_read(0, &s));
    fb_stream(1, 5000);
    fb_stream(0, l.time_us + 1);
    assert(arc_snapshot(&l)); /* no resurrection of frame 11 from the file */
    send_byte(a[1]); receive(b[0]);
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
    assert(arc_snapshot(&l)); /* dead writer must not resurrect the earlier epoch's file */
    assert(!talkman_still_read(0, &s));
    assert(!pipe(a) && !pipe(b));
    pid = fork();
    assert(pid >= 0);
    if (!pid) {
        awb_send(13);
        unsigned word = 42;
        assert(fb_publish(1, FB_STILL, 13, 0, 5000, &word, sizeof(word)));
        send_byte(b[1]);
        receive(a[0]);
        _exit(0);
    }
    receive(b[0]);
    assert(!arc_snapshot(&l) && l.frame == 13);
    unsigned word;
    assert(fb_read(1, FB_STILL, FB_FRAME, 13, 0, &word, sizeof(word)) == 1 && word == 42);
    fb_stream(1, 0);
    assert(fb_read(1, FB_STILL, FB_FRAME, 13, 0, &word, sizeof(word)) != 1);
    assert(!arc_snapshot(&l) && l.frame == 13);
    /* Camera closed right after a photo: the renderer (another process) still
     * reads the last stream, a next exposure prediction is gone. After the
     * next configure the closed stream is gone too. */
    for (unsigned closed = 1; closed <= 2; ++closed) {
        fb_stream(0, closed == 1 ? 0 : l.time_us + 1);
        pid_t reader = fork();
        assert(reader >= 0);
        if (!reader) {
            struct talkman_dng_meta late;
            int miss = arc_snapshot(&l);
            assert(closed == 1 ? !miss && l.frame == 13 : miss);
            assert(!talkman_still_read(0, &s));
            assert(talkman_dngm_load("dng", 0, 20, &late) && late.black[0] == 90);
            _exit(0);
        }
        assert(waitpid(reader, &status, 0) == reader && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    send_byte(a[1]);
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
    puts("PASS file/board endpoints, stale and invalid samples, old peers, DNG duplicate and expiry, epoch");
    puts("PASS producer death, stale legacy file rejected, restart, camera isolation and close");
    return 0;
}
