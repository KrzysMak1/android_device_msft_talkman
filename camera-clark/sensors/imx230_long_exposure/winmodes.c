/* Clark picker adapter. The DCC candidate is a policy hint from re10.
 * Log Clark timing from the selected descriptor. Windows FLL requires
 * the matched module DCC and the sensor's read-back SMIA++ limits.
 */
#include <android/log.h>
#include <cutils/properties.h>
#include <string.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include "clark_sensor_abi.h"
#include "winmodes_policy.h"
#include "native_roi_profile.h"

#define TAG "TalkmanWinModes"

typedef int (*clark_picker)(void *, unsigned *);
struct clark_ops {
    clark_picker pick;
    uintptr_t linecount;
    uintptr_t init;
};
_Static_assert(sizeof(struct clark_ops) == 12, "Clark extension prefix ABI");

static clark_picker native_pick;
static const struct ducati_sensor_lib *sensor;

static int word(const struct ducati_setting *table, unsigned address)
{
    int hi = -1, lo = -1;
    for (unsigned i = 0; i < table->size; ++i) {
        const struct ducati_reg *reg = &table->regs[i];
        if (reg->address == address) {
            if (hi >= 0 || reg->value > 255)
                return -1;
            hi = reg->value;
        } else if (reg->address == address + 1) {
            if (lo >= 0 || reg->value > 255)
                return -1;
            lo = reg->value;
        }
    }
    return hi >= 0 && lo >= 0 ? hi * 256 + lo : -1;
}

static int usable_still(unsigned id, unsigned width, unsigned height)
{
    const struct ducati_mode_info *mode = &sensor->modes.mode[id];
    const struct ducati_setting *table = &sensor->resolutions.setting[id];
    const struct ducati_crop *crop = &sensor->crops.mode[id];
    const struct ducati_csid_lut *lut = &sensor->csi.mode[id].csid.lut;
    return mode->width == width && mode->height == height && mode->mode == 1 &&
            mode->binning == 1 && !mode->pdaf &&
            !crop->left && !crop->right && !crop->top && !crop->bottom &&
            lut->count == 3 && lut->vc[0].cid == 0 &&
            lut->vc[0].dt == 0x2b && lut->vc[0].decode == 2 &&
            word(table, 0x034c) == (int)width && word(table, 0x034e) == (int)height &&
            word(table, 0x040c) == (int)width && word(table, 0x040e) == (int)height &&
            word(table, 0x0342) == mode->line_length &&
            word(table, 0x0340) == mode->frame_length;
}

#include "winmodes_dpcm.inc"
#include "winmodes_native.inc"

static int pick_with_windows_policy(void *context, unsigned *index)
{
    const int rc = native_pick(context, index);
    if (rc || !context || !index || *index >= sensor->modes.count)
        return rc;
    const uint8_t *state;
    /* sensor_pick_resolution writes these fields before BLX at 0x132dc.
     * Use copies for the vendor-owned opaque objects. */
    memcpy(&state, (const uint8_t *)context + 4, sizeof(state));
    if (!state)
        return rc;
    uint16_t width, height;
    uint32_t mask, hfr;
    float fps;
    memcpy(&width, state + 0x188, sizeof(width));
    memcpy(&height, state + 0x18a, sizeof(height));
    memcpy(&fps, state + 0x1a4, sizeof(fps));
    memcpy(&mask, state + 0x1b8, sizeof(mask));
    memcpy(&hfr, state + 0x1bc, sizeof(hfr));
    unsigned fps100 = fps >= 1.f && fps <= 240.f ? (unsigned)(fps * 100.f + .5f) : 0;
    enum win_role role = WIN_PREVIEW;
    if (mask & WIN_STREAM_RAW)
        role = WIN_RAW_BUNDLE;
    else if (mask & WIN_STREAM_VIDEO)
        role = WIN_VIDEO;
    else if (mask & WIN_STREAM_SNAPSHOT)
        role = WIN_STILL;
    unsigned dcc = win_candidate(role, width, height, fps100);
    unsigned native = *index;
    if (native_modes_installed) {
        const int ext_level = __atomic_load_n(&re16_native_level, __ATOMIC_ACQUIRE);
        if (ext_level > 0) {
            /* Preserve Clark RAW10 iHDR (slot 5) when Clark requested iHDR (5/6),
             * because Windows 0xFF11 RAW14 iHDR is unsupported by VFE44 and skipped
             * by Windows itself. */
            if (native == 5 || native == 6) {
                *index = 5;
                __android_log_print(ANDROID_LOG_INFO, TAG,
                    "RE16_NATIVEMODES_PICK level=%d req=%ux%u mask=0x%x fps100=%u hfr=%u "
                    "native=%u slot=5 dcc=0 ihdr_fallback=1",
                    ext_level, width, height, mask, fps100, hfr, native);
            } else {
                const unsigned chosen = win_native_dcc_ext(mask, width, height, fps100, hfr, ext_level);
                const struct talkman_native_mode *mode = talkman_native_any_mode(chosen);
                const int dpcm_cap = talkman_native_is_dpcm_mode(mode);
                const int preview_ok = __atomic_load_n(&native_preview_active, __ATOMIC_ACQUIRE);
                if (dpcm_cap && !preview_ok) {
                    if (chosen == 14) {
                        *index = 4; /* preserved Clark HFR RAW10 */
                        mode = 0;
                    } else {
                        mode = 0;
                    }
                }
                if (mode) {
                    *index = mode->slot;
                    if (dpcm_cap)
                        native_preview_arm();
                } else if (chosen != 14) {
                    *index = native == 0 ? 0 : native == 4 ? 4 : 2;
                }
                __android_log_print(ANDROID_LOG_INFO, TAG,
                    "RE16_NATIVEMODES_PICK level=%d req=%ux%u mask=0x%x fps100=%u hfr=%u "
                    "native=%u slot=%u dcc=%u variant=%s",
                    ext_level, width, height, mask, fps100, hfr, native, *index,
                    mode ? mode->dcc : (*index == 2 ? 2 : *index == 0 ? 1 : 0),
                    dpcm_cap && mode ? native_preview_name(native_preview_variant) :
                    dpcm_cap ? "inactive" : "-");
            }
        } else {
            /* Legacy persist.camera.talkman.nativemodes=1 path unchanged. */
            unsigned chosen = native < 4 ? win_native_dcc(mask, width, height, fps100, hfr) : 0;
            const struct talkman_native_mode *mode = talkman_native_mode(chosen);
            const int binned = mode && mode->binning == 2;
            /* Binned preview off (property, unknown variant or a tripped guard):
             * keep Clark's own choice for the request. */
            if (binned && !__atomic_load_n(&native_preview_active, __ATOMIC_ACQUIRE))
                mode = 0;
            *index = mode ? mode->slot : native >= 7 ? 0 : native;
            if (mode && binned)
                native_preview_arm();
            __android_log_print(ANDROID_LOG_INFO, TAG,
                "NATIVEMODES_PICK req=%ux%u mask=0x%x fps100=%u hfr=%u native=%u slot=%u dcc=%u"
                " preview=%s",
                width, height, mask, fps100, hfr, native, *index,
                mode ? mode->dcc : *index == 2 ? 2 : 0,
                binned && mode ? native_preview_name(native_preview_variant) :
                binned ? "inactive" : "-");
        }
    } else {
        int still = win_exact_still(mask, width, height, dcc, hfr, fps100);
        if (still >= 0 && (native == 0 || native == 2) &&
                usable_still((unsigned)still, width, height))
            *index = (unsigned)still;
        const int dpcm = win_dpcm_slot(mask, width, height, dcc, fps100, hfr, dpcm_video_mode);
        if (dpcm_video_mode && dpcm >= 0)
            *index = (unsigned)dpcm;
        else if (*index >= 7)
            *index = 0; /* Full-size native fallback; never hand DPCM to a RAW stream. */
    }
    const struct ducati_mode_info *actual = &sensor->modes.mode[*index];
    if (!native_modes_installed && *index >= 7)
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "WINMODES_DPCM_PICK dcc=%u slot=%u dt=0x30 decode=5", dcc, *index);
    __android_log_print(ANDROID_LOG_INFO, TAG,
            "WINMODES_PICK req=%ux%u mask=0x%x hfr=%u fps100=%u role=%u"
            " native=%u chosen=%u clark=%ux%u bin=%u ll=%u descriptor_fll=%u"
            " vt=%u op=%u dcc_hint=%u",
            width, height, mask, hfr, fps100, (unsigned)role, native, *index,
            actual->width, actual->height, actual->binning, actual->line_length,
            actual->frame_length, actual->vt_clock, actual->output_clock,
            dcc);
    return rc;
}

static void register_roi_tables(const struct ducati_sensor_lib *lib)
{
    // Keep the default in sync with HAL3's scaler and 3A mapping.
    if (!native_preview_active || !property_get_bool(TALKMAN_ROI_MAP_PROP, 1))
        return;
    void *observer = dlopen("libtalkman_sensor_ack.so", RTLD_NOW | RTLD_NOLOAD);
    if (!observer)
        return;
    talkman_roi_register_fn register_tables = (talkman_roi_register_fn)
            dlsym(observer, "talkman_sensor_roi_tables_v1");
    if (register_tables) {
        const struct talkman_roi_tables tables = {
            .wide = lib->resolutions.setting[talkman_native_mode(11)->slot].regs,
            .full = lib->resolutions.setting[talkman_native_mode(12)->slot].regs,
            .start = lib->start.regs,
            .stop = lib->stop.regs,
        };
        register_tables(&tables);
    }
    if (__atomic_load_n(&re16_native_level, __ATOMIC_ACQUIRE) > 0) {
        talkman_roi_register_ext_fn register_ext = (talkman_roi_register_ext_fn)
                dlsym(observer, "talkman_sensor_roi_tables_ext_v1");
        if (register_ext) {
            const struct talkman_roi_tables_ext ext = {
                .crop16 = lib->resolutions.setting[talkman_native_ext_mode(16)->slot].regs,
                .crop17 = lib->resolutions.setting[talkman_native_ext_mode(17)->slot].regs,
                .crop15 = lib->resolutions.setting[talkman_native_ext_mode(15)->slot].regs,
            };
            register_ext(&ext);
        }
    }
    dlclose(observer);
}

void talkman_winmodes_install(struct ducati_sensor_lib *lib, uintptr_t base)
{
    char re16_val[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_RE16_NATIVE_MODES_PROP, re16_val, "0");
    const int ext_level = talkman_re16_nativemodes_parse(re16_val);
    const int native = ext_level > 0 || property_get_bool(TALKMAN_NATIVE_MODES_PROP, 0);
    if (!native && !property_get_bool("persist.camera.talkman.winmodes", 0))
        return;

    struct clark_ops *ops;
    memcpy(&ops, (const uint8_t *)lib + 0x1734, sizeof(ops));
    const uint8_t picker_entry[] = {0x2d, 0xe9, 0xf0, 0x43, 0x99, 0xb0, 0x05, 0x46};
    if ((uintptr_t)ops != base + 0x9c18 || (uintptr_t)ops->pick != base + 0x1711 ||
            ops->linecount != base + 0xe39 || ops->init != base + 0x189d ||
            memcmp((const void *)(base + 0x1710), picker_entry, sizeof(picker_entry)) ||
            lib->modes.count != 7 || lib->resolutions.count != 7 ||
            lib->csi.count != 7 || lib->crops.count != 7) {
        __android_log_print(ANDROID_LOG_WARN, TAG, "WINMODES_REJECT picker ABI");
        return;
    }
    for (unsigned i = 0; i < lib->resolutions.count; ++i) {
        const struct ducati_setting *table = &lib->resolutions.setting[i];
        if (!table->regs || !table->size || table->size > 256 ||
                table->addr_type != 2 || table->data_type != 1) {
            __android_log_print(ANDROID_LOG_WARN, TAG,
                    native ? "NATIVEMODES_REJECT table=%u" : "WINMODES_REJECT table=%u", i);
            return;
        }
    }
    /* Publish the optional mode table and checked callback before open returns. */
    sensor = lib;
    char binned[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.winmodes_binned", binned, "0");
    if (native) {
        __atomic_store_n(&native_modes_installed, !install_native_modes(lib, ext_level), __ATOMIC_RELEASE);
        __android_log_print(native_modes_installed ? ANDROID_LOG_INFO : ANDROID_LOG_WARN,
            TAG, "NATIVEMODES_INIT installed=%d re16_level=%d inck=24000000",
            native_modes_installed, ext_level);
        if (native_modes_installed)
            register_roi_tables(lib);
        if (!native_modes_installed && !property_get_bool("persist.camera.talkman.winmodes", 0))
            return;
    } else if ((!strcmp(binned, "1") || !strcmp(binned, "2")) &&
        property_get_bool("persist.camera.talkman.winmodes_stream", 0)) {
        const unsigned video = binned[0] == '1' ? 13 : 10;
        if (install_dpcm_modes(lib, video))
            __android_log_print(ANDROID_LOG_WARN, TAG, "WINMODES_DPCM_REJECT video_dcc=%u", video);
        else {
            dpcm_video_mode = video;
            __android_log_print(ANDROID_LOG_INFO, TAG, "WINMODES_DPCM_INIT video_dcc=%u", video);
        }
    }
    native_pick = ops->pick;
    clark_picker replacement = pick_with_windows_policy;
    memcpy(ops, &replacement, sizeof(replacement));
    __android_log_print(ANDROID_LOG_INFO, TAG, "WINMODES_INIT picker=clark-1711");
}
