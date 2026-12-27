/* Real AEC owner, export, ISP callbacks and DMI writer path. Host is non-PIE
 * so Android 32-bit event pointers can refer to static fixture storage. */
#define main flash_test_main
#include "aec_live_route_test.c"
#undef main
#undef LOG

static const char *mode = "2";
static int tone_property(const char *name, char *value)
{
    if (!strcmp(name, TALKMAN_RE16_TONE_IDX_PROPERTY))
        return sprintf(value, "%s", mode);
    if (!strcmp(name, TALKMAN_TONE_INDEX_PROPERTY) ||
        !strcmp(name, "persist.camera.talkman.wingammaauto") ||
        !strcmp(name, "persist.camera.talkman.winltm") ||
        !strcmp(name, "persist.camera.talkman.winltmalgo") ||
        !strcmp(name, "persist.vendor.camera.talkman.re16.ltm"))
        return sprintf(value, "1");
    value[0] = 0;
    return 0;
}

static uint64_t unity(void) { return (UINT64_C(256) << 32) | 256; }
static int bridge;
static void *isp_open(const char *name, int flags)
{
    if (!strcmp(name, "/vendor/lib/libtalkman_windows_af.so"))
        return &bridge;
    return stub_dlopen(name, flags);
}
static void *isp_sym(void *handle, const char *name)
{
    if (handle == &bridge && !strcmp(name, "talkman_windows_aec_tone_sample_v1"))
        return (void *)talkman_windows_aec_tone_sample_v1;
    if ((handle == &g_front_sensor && !strcmp(name, "talkman_ducati_components_q8")) ||
        (handle == &g_rear_sensor && !strcmp(name, "talkman_sensor_components_q8")))
        return (void *)unity;
    return NULL;
}

#define dlopen isp_open
#define dlsym isp_sym
#define dlclose stub_dlclose
#include "../../windows_gamma/windows_tone_index.c"
#include "../../windows_gamma/windows_gamma_bridge.c"
#undef LOG
/* Android's 4-byte context mutex has no room for a host pthread_mutex_t. */
static pthread_mutex_t platform_lock = PTHREAD_MUTEX_INITIALIZER;
static _Alignas(8) uint8_t ctx[0x4000], priv[0x4000], chroma[0xe854], payload[0x100];
#define pthread_mutex_lock(p) pthread_mutex_lock((void *)(p) == ctx+0x10 ? &platform_lock : (p))
#define pthread_mutex_unlock(p) pthread_mutex_unlock((void *)(p) == ctx+0x10 ? &platform_lock : (p))
#define guard ltm_guard
#define now_us ltm_now_us
#include "../../windows_gamma/windows_ltm_hook.c"
#undef guard
#undef now_us

static int callback(void *m, void *c, void *e) { (void)m; (void)c; (void)e; return 1; }
static int expect_windows;
static int writer(void *c, void *p)
{
    assert(c == ctx && p == priv);
    assert((memcmp(priv+0x350, windows_ltm_sc, 256) == 0) == expect_windows);
    return 1;
}

static void check(unsigned front, unsigned video, const char *file)
{
    static uint8_t ae[0x9854], out[0xd00];
    const unsigned ll = front ? 2750 : 6024, vt = front ? 99840000 : 600000000;
    const unsigned fl = front ? (video ? 1211 : 2084) : (video ? 3320 : 4150);
    uint64_t start = now_us();
    unsigned session = 0x10000;
    talkman_windows_aec_stream_v1(front, start, session, 0);
    talkman_windows_aec_stream_v1(front, start, session, 1);
    setup_ctx(ae, ll, vt, fl, 0);
    setup_out(out, 19, 100, 1, 50, ll, vt, 0, 0, 0);
    talkman_windows_aec_native(ae, 57, NULL, out, 1);
    struct ae_state *s = &state[front];
    seed_windows_reply(s, 20, 10000, 256, 256, 110, 1, now_us());
    s->result.profile = front;
    s->result.factory_base_iso = front ? 110 : 80;
    s->result.reserved = talkman_aec_tone_pack(371);
    setup_out(out, 21, 100, 1, 50, ll, vt, 0, 0, 0);
    talkman_windows_aec_native(ae, 57, NULL, out, 1);
    assert(!s->fallback && s->tone_ring_head == 1);

    FILE *f = fopen(file, "rb");
    assert(f && !fseek(f, 0x3004, SEEK_SET));
    assert(fread(chroma, 1, sizeof(chroma), f) == sizeof(chroma));
    fclose(f);
    memset(ctx, 0, sizeof(ctx));
    memset(priv, 0, sizeof(priv));
    /* Rear legacy provider enables this pair. Front uses unmodified tuning. */
    if (!front) {
        put32(chroma, 0xe49c, 1);
        put_float(chroma, 0xe4c8, 1);
        put32(chroma, 0xe7b0, 256);
        put32(chroma, 0xe4d4, 320);
    }
    put32(ctx, 0x1c, (uintptr_t)chroma);
    put32(ctx, 0x312c, (uintptr_t)priv);
    put32(ctx, 0x50, 1);
    put32(ctx, 0x5c, 1);
    put32(ctx, 0x3114, 1);
    put32(priv, 0x3e94, 5);
    uint32_t event[6] = {0, session|1, 0, 0, 0, (uintptr_t)payload};
    put32(payload, 0xa0, 21);
    put32(payload, 0x34, 37);
    put_float(payload, 4, 1);
    struct gamma_state *owner = gamma_slots;
    *owner = (struct gamma_state){.context=ctx, .private_state=priv, .session=session,
                                   .fingerprint=gamma_fnv(chroma+0x4080, 0x104)};
    assert(gamma_profile(owner->fingerprint) == (int)front);
    assert(talkman_gamma_aec(NULL, ctx, event, callback));
    uint32_t frame, source;
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == 371);
    assert(frame == 21 && source == 20);
    struct windows_tone_sample sample;
    assert(!talkman_tone_sample(front, session+0x10000, &owner->aec, now_us(), &sample));
    assert(!talkman_tone_sample(!front, session, &owner->aec, now_us(), &sample));
    assert(!talkman_tone_sample(front, session, &owner->aec, s->received+250001, &sample));
    owner->aec.frame++;
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == -1);
    owner->aec.frame--;
    s->tone_ring[0].gain_q8 = 512;
    expect_windows = 0;
    assert(talkman_ltm_aec(NULL, ctx, event, callback));
    assert(talkman_ltm_dmi(ctx, priv, writer));
    assert(talkman_ltm_streamoff(NULL, ctx, event, callback));
    s->tone_ring[0].gain_q8 = 256;
    assert(talkman_ltm_aec(NULL, ctx, event, callback));
    expect_windows = !front || video;
    assert(talkman_ltm_dmi(ctx, priv, writer));
    assert(!expect_windows || slots[0].tone.index == 371);
    /* A reused event ID cannot make a 2x sample describe a 1x exposure. */
    s->tone_ring[0].gain_q8 = 512;
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == -1);
    expect_windows = 0;
    assert(talkman_ltm_dmi(ctx, priv, writer));
    s->tone_ring[0].gain_q8 = 256;
    expect_windows = !front || video;
    assert(talkman_ltm_dmi(ctx, priv, writer));
    /* Invalidate after the AEC callback, before the next queue. */
    talkman_windows_aec_stream_v1(front, start, session, 2);
    expect_windows = 0;
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == -1);
    assert(talkman_ltm_dmi(ctx, priv, writer));
    mode = "1";
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == 37);
    expect_windows = !front;
    assert(talkman_ltm_dmi(ctx, priv, writer));
    mode = "";
    assert(gamma_base_reference(ctx, priv, owner, &frame, &source) == 37);
    mode = "2";
    assert(talkman_ltm_streamoff(NULL, ctx, event, callback));
    talkman_windows_aec_close(ae);
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    extra_property = tone_property;
    for (unsigned i = 0; i < 4; ++i)
        check(i / 2, i % 2, argv[i+1]);
    puts("tone: 4 gamma routes, 3 LTM routes, disabled front still, gain mismatch, invalidation and legacy fallback OK");
}
