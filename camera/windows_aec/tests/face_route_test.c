/* Run the real op21/47 callback and face-to-BG projection. */
#define main flash_test_main
#include "aec_live_route_test.c"
#undef main

static const char *tracking;
static int props(const char *name, char *value)
{
    if (!strcmp(name, "persist.vendor.camera.talkman.re16.facetrack"))
        return sprintf(value, "%s", tracking);
    if (!strcmp(name, "persist.camera.talkman.winfrontface") ||
        !strcmp(name, "persist.camera.talkman.winrearface"))
        return sprintf(value, "1");
    value[0] = 0;
    return 0;
}

static uint8_t ctx[0x9854];
static struct ae_state *start_stream(unsigned front, const char *mode)
{
    tracking = mode;
    uint64_t start = now_us();
    talkman_windows_aec_stream_v1(front, start, 0x10000, 0);
    talkman_windows_aec_stream_v1(front, start, 0x10000, 1);
    setup_ctx(ctx, front ? 2750 : 6024, front ? 99840000 : 600000000, front ? 1211 : 3320, 0);
    uint8_t out[0xd00];
    setup_out(out, 1, 100, 1, 50, get32(ctx, 0x43b0), get32(ctx, 0x43ac), 0, 0, 0);
    talkman_windows_aec_native(ctx, 57, NULL, out, 1);
    put32(ctx, 0x44d4, 2000);
    put32(ctx, 0x44d8, 1600);
    put32(ctx, 0x44ec, 1000);
    put32(ctx, 0x44f0, 800);
    return &state[front];
}

static void submit(const struct talkman_face_box *boxes, unsigned count)
{
    uint8_t event[0x88] = {0};
    put32(event, 0x84, count);
    if (count && count <= 7)
        memcpy(event+8, boxes, count*sizeof(*boxes));
    talkman_windows_aec_native(ctx, 21, event, NULL, 1);
}

static void check(unsigned front)
{
    struct talkman_face_box boxes[7] = {{100,100,100,100}, {465,365,70,70}};
    for (unsigned opt = 0; opt <= 1; ++opt) {
        struct ae_state *s = start_stream(front, opt ? "1" : "0");
        submit(boxes, 1);
        assert(s->face.event_us);
        s->face.event_us -= 250001;
        submit(boxes, 2);
        assert(s->face.box.x == (opt ? 100u : 465u));
        submit(NULL, 0);
        submit(boxes, 2);
        assert(s->face.box.x == 465);
        put32(ctx, 0x44dc, 100);
        put32(ctx, 0x44e0, 100);
        put32(ctx, 0x44e4, 800);
        put32(ctx, 0x44e8, 600);
        talkman_windows_aec_native(ctx, 47, ctx, NULL, 1);
        assert(!s->face.event_us);
        struct talkman_face_box cropped[7] = {{99,100,500,500}, [6]={800,600,100,100}};
        submit(cropped, 7);
        if (!opt) {
            assert(!s->face.event_us);
            continue;
        }
        assert(s->face.box.x == 800);
        static const struct talkman_awb_grid grid = {.h=64,.v=48,.region_w=32,.region_h=34};
        uint16_t edges[4];
        uint64_t stamp = s->face.event_us;
        assert(talkman_front_face_edges(&s->face, &s->face_geometry, &grid, stamp+250000, edges));
        assert(edges[0]==1600 && edges[1]==1200 && edges[2]==1800 && edges[3]==1400);
        assert(!talkman_front_face_edges(&s->face, &s->face_geometry, &grid, stamp+250001, edges));
        submit(NULL, 8);
        assert(!s->face.event_us);
        submit(cropped, 7);
        put32(ctx, 0x44dc, 101);
        talkman_windows_aec_native(ctx, 47, ctx, NULL, 1);
        assert(!s->face.event_us);
        put32(ctx, 0x44e4, UINT32_MAX);
        submit(cropped, 7);
        assert(!s->face.event_us);
    }
    talkman_windows_aec_close(ctx);
}

int main(void)
{
    extra_property = props;
    check(0);
    check(1);
    puts("face: both profiles, legacy, tracking gap, expiry, loss, crop and slot bounds OK");
    struct ae_state *s = start_stream(0, "1");
    unsigned count;
    while (scanf("%u", &count) == 1) {
        if (!count) {
            put32(ctx, 0x44dc, 100);
            put32(ctx, 0x44e0, 100);
            put32(ctx, 0x44e4, 800);
            put32(ctx, 0x44e8, 600);
            talkman_windows_aec_native(ctx, 47, ctx, NULL, 1);
            assert(!s->face.event_us);
            continue;
        }
        struct talkman_face_box b[7];
        assert(count && count <= 7);
        for (unsigned i = 0; i < count; ++i)
            assert(scanf("%u%u%u%u", &b[i].x, &b[i].y, &b[i].w, &b[i].h) == 4);
        if (s->face.event_us)
            s->face.event_us -= 250001;
        submit(b, count);
        printf("%u %u\n", s->face.previous_x, s->face.previous_y);
    }
}
