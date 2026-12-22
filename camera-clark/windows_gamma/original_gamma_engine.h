#ifndef TALKMAN_ORIGINAL_GAMMA_ENGINE_H
#define TALKMAN_ORIGINAL_GAMMA_ENGINE_H
/* Exact original temporal gamma adapter and SoC251 VFE conversion.
 * Requires the pinned PE loader and original owner tuning. This math component
 * does not assert that its explicit inputs are applied to a physical frame.
 * Caller owns input provenance, session reset and deadline enforcement.
 */
#include <math.h>
struct original_gamma_input {
    uint32_t analog_q8, digital_q8, normalized_flag, temporal_control;
    float exposure_adjustment;
};
struct original_gamma_engine {
    uintptr_t adapter;
    uint8_t *settings, *descriptor, *table, *result, *context, *block;
};
static void original_gamma_destroy(struct original_gamma_engine *e)
{
    if (!e) return;
    if (e->adapter) {
        FN(f3,0x48bb54)(e->adapter,0,0);
        pool_free((void *)e->adapter);
    }
    free(e->settings); free(e->descriptor); free(e->table);
    free(e->result); free(e->context); free(e->block);
    memset(e,0,sizeof(*e));
}
static int original_gamma_construct(struct original_gamma_engine *e,uintptr_t tuning)
{
    if (!e || !tuning || e->adapter || e->settings) return 1;
    e->settings=calloc(1,0x3ac); e->descriptor=calloc(1,0x30);
    e->table=calloc(1,256); e->result=calloc(1,0xc10);
    e->context=calloc(1,0xb8); e->block=calloc(1,0xc00);
    if (!e->settings || !e->descriptor || !e->table || !e->result ||
        !e->context || !e->block) goto failed;
    e->adapter=FN(f1,0x48bab8)(tuning);
    if (!e->adapter) goto failed;
    FN(f1,0x48c71c)((uintptr_t)e->settings);
    /* CResults+1954 native mono curve description. The preceding16 bytes
     * are gamma result inputs/flags as consumed by original48bba8. */
    uint32_t description[4]={0,256,8,(uintptr_t)e->table};
    memcpy(e->descriptor+0x10,description,sizeof(description));
    *(uintptr_t *)(e->context+0x48)=(uintptr_t)(e->result+0x60);
    return 0;
failed:
    original_gamma_destroy(e); return 2;
}
/* The AE result byte at CResults+0x1950 is independent of the normalized
 * statistics flag. The PE adapter handles the sign and the in-place LUT
 * resampling. Callers with an original per-frame AE result can pass its byte. */
static int original_gamma_frame_with_descriptor(struct original_gamma_engine *e,
        const struct original_gamma_input *q,uint8_t descriptor_flag,uint8_t byte_curve[256],
        uint16_t rgb_vfe[768])
{
    if (!e || !e->adapter || !q || !byte_curve || !rgb_vfe ||
        q->analog_q8<256 || q->analog_q8>4096 ||
        q->digital_q8<256 || q->digital_q8>65535 ||
        q->normalized_flag>1 || q->temporal_control>255 ||
        !isfinite(q->exposure_adjustment) ||
        q->exposure_adjustment < -16 || q->exposure_adjustment > 16) return 1;
    /* The bound above protects math inputs; it does not advertise a Windows
     * or Camera2 EV range. Real settings must come from the original producer. */
    uint32_t input[3]={q->normalized_flag,q->analog_q8,q->digital_q8};
    uint32_t control=q->temporal_control;
    memcpy(e->settings+0x150,&q->exposure_adjustment,sizeof(float));
    e->descriptor[0x0c]=descriptor_flag;
    FN(f5,0x48bba8)(e->adapter,(uintptr_t)input,
            (uintptr_t)(e->settings+0x140),(uintptr_t)e->descriptor,
            (uintptr_t)&control);
    FN(f3,0x48f41c)(0,(uintptr_t)(e->descriptor+0x10),(uintptr_t)e->result);
    uint32_t config[64]={1,0,0x1040001a,0x1050000e,0xc00};
    config[0x80/4]=(uintptr_t)e->block;
    if (FN(f4,0x4810f0)(0,(uintptr_t)config,0,(uintptr_t)e->context)) return 2;
    memcpy(byte_curve,e->table,256);
    for (unsigned c=0;c<3;++c)
        memcpy(rgb_vfe+c*256,e->block+c*0x400,512);
    return 0;
}
static int original_gamma_frame(struct original_gamma_engine *e,
        const struct original_gamma_input *q,uint8_t byte_curve[256],
        uint16_t rgb_vfe[768])
{
    return original_gamma_frame_with_descriptor(e,q,0,byte_curve,rgb_vfe);
}
#endif
