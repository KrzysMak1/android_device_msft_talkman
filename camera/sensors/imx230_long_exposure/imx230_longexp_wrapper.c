/* Talkman IMX230 exposure extension, validated at 0.8/1/2/4 seconds and back
 * to10ms on RM-1104. The original Clark sensor library/calibration stay loaded.
 * See README.md for evidence, rollback property and remaining EXIF limitation.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <android/log.h>
#include <cutils/properties.h>
#include "clark_sensor_abi.h"
#include "native_modes.h"
#include "gain_snapshot.h"
#include "pdaf_sensor_regs.h"

#define TAG "TalkmanLongExp"
#define ORIGINAL_PATH "/vendor/lib/libmmcamera_mot_imx230_clark.so"
#define ENABLE_PROPERTY "persist.camera.talkman.longexp"
#define GAIN_SPLIT_PROPERTY "persist.camera.talkman.wingainsplit"
#define CLARK_MAX_TOTAL_GAIN 126.78125f
#define SENSOR_DIGITAL_UNITY 0x0100U
#define ORIGINAL_MAX_LINES 65515U
/* 398407 * 6024 / 600 MHz = 4.00000628 s, conservative across Clark modes. */
#define EXPERIMENTAL_MAX_LINES 398407U
#define MAX_SHIFT 7U
#define MAX_CALLER_ENTRIES 700U

void talkman_winmodes_install(struct ducati_sensor_lib *lib, uintptr_t base);

static pthread_once_t initialize_once = PTHREAD_ONCE_INIT;
static void *original_handle;
static struct ducati_sensor_lib *original_library;
static int (*original_fill)(uint32_t, uint32_t, uint32_t, uint32_t,
        int32_t, uint32_t, struct ducati_setting *);
static int (*original_calculate)(float,uint32_t,struct ducati_exposure *);
static int windows_gain_split;
static unsigned split_reports;
struct gain_record {uint32_t analog,digital,q8,analog_q8,digital_q8,requested_q8,lines;};
static struct gain_record gain_records[8];
static unsigned gain_cursor;
static pthread_mutex_t gain_lock=PTHREAD_MUTEX_INITIALIZER;
static uint32_t last_sensor_gain_q8;
static uint64_t last_sensor_components __attribute__((aligned(8)));
static uint32_t last_matched_analog_code,last_matched_digital_code;
static struct talkman_gain_snapshot last_gain_snapshot;
static struct talkman_exposure_program last_exposure_program;
static struct talkman_exposure_program_v3 program_history[TALKMAN_PROGRAM_HISTORY_COUNT];
static unsigned program_cursor,program_count;
__attribute__((visibility("default"))) int talkman_sensor_exposure_program_v3(unsigned index,struct talkman_exposure_program_v3 *out)
{
    if(!out)return -EINVAL;
    memset(out,0,sizeof(*out));pthread_mutex_lock(&gain_lock);
    if(index<program_count)*out=program_history[(program_cursor+TALKMAN_PROGRAM_HISTORY_COUNT-1-index)%TALKMAN_PROGRAM_HISTORY_COUNT];
    pthread_mutex_unlock(&gain_lock);return out->version==3?0:-ENODATA;
}

__attribute__((visibility("default"))) int talkman_sensor_exposure_program_v2(struct talkman_exposure_program *out)
{
    if(!out)return -EINVAL;
    pthread_mutex_lock(&gain_lock);
    *out=last_exposure_program;
    pthread_mutex_unlock(&gain_lock);
    return out->version==2?0:-ENODATA;
}
__attribute__((visibility("default"))) int talkman_sensor_gain_snapshot_v1(struct talkman_gain_snapshot *out)
{
    if(!out)return -EINVAL;
    pthread_mutex_lock(&gain_lock);
    *out=last_gain_snapshot;
    pthread_mutex_unlock(&gain_lock);
    return out->version==1?0:-ENODATA;
}
__attribute__((visibility("default"))) uint64_t talkman_sensor_components_q8(void)
{
    return __atomic_load_n(&last_sensor_components,__ATOMIC_ACQUIRE);
}
__attribute__((visibility("default"))) uint32_t talkman_sensor_gain_q8(void)
{
    return __atomic_load_n(&last_sensor_gain_q8,__ATOMIC_ACQUIRE);
}
/* Select the live calculator, including the latched property value. */
__attribute__((visibility("default"))) int talkman_sensor_wingainsplit_active_v1(void)
{
    return windows_gain_split;
}
static int calculate_split_gain(float requested, uint32_t lines, struct ducati_exposure *out)
{
    int result = original_calculate(requested, lines, out);
    if (result || !out || !(requested >= 1.f && requested <= CLARK_MAX_TOTAL_GAIN)
            || !(out->sensor_real_gain >= 1.f && out->sensor_real_gain <= 8.f)
            || out->sensor_real_gain > requested)
        return result;

    /* Clark retains its analog quantizer. The sensor module passes the
     * residual to VFE separately and forwards the register code to fill. */
    out->sensor_digital_gain = SENSOR_DIGITAL_UNITY;
    out->sensor_real_digital_gain = 1.f;
    out->digital_gain = requested / out->sensor_real_gain;
    unsigned report = __atomic_fetch_add(&split_reports, 1, __ATOMIC_RELAXED);
    if (report < 32 || report % 128 == 0)
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "WIN_GAIN_SPLIT requested=%.5f analog=%.5f analog_reg=0x%x"
                " sensor_dg_reg=0x%04x isp_dg=%.5f lines=%u",
                (double)requested, (double)out->sensor_real_gain, out->register_gain,
                out->sensor_digital_gain, (double)out->digital_gain, out->line_count);
    return result;
}

static int calculate_actual_gain(float requested,uint32_t lines,struct ducati_exposure *out)
{
    int result = windows_gain_split ? calculate_split_gain(requested, lines, out)
                                    : original_calculate(requested, lines, out);
    if(result==0&&out) {
        float real=out->sensor_real_gain*out->sensor_real_digital_gain;
        if(real>=1.f&&real<256.f&&requested>=1.f&&requested<=256.f) {
            pthread_mutex_lock(&gain_lock);
            gain_records[gain_cursor++%8]=(struct gain_record){
                out->register_gain,out->sensor_digital_gain,(uint32_t)(real*256.f+.5f),
                (uint32_t)(out->sensor_real_gain*256.f+.5f),
                (uint32_t)(out->sensor_real_digital_gain*256.f+.5f),
                (uint32_t)(requested*256.f+.5f),out->line_count};
            pthread_mutex_unlock(&gain_lock);
        }
    }
    return result;
}
__attribute__((visibility("default"))) void *sensor_open_lib(void);
int talkman_apply_windows_geometry(struct ducati_sensor_lib *lib);

/* Retain the caller's allocation and ownership. The selected sensor_modules ELF
 * allocates 0x15e0 bytes (=700*8) and validates 1..700 entries before writing/freeing.
 */
static int fill_long_exposure(uint32_t gain, uint32_t digital_gain,
        uint32_t requested_lines, uint32_t requested_frame_lines,
        int32_t luma, uint32_t hdr, struct ducati_setting *setting)
{
    if (setting == NULL || setting->regs == NULL || original_fill == NULL
            || requested_lines == 0 || requested_lines > EXPERIMENTAL_MAX_LINES) {
        return -EINVAL;
    }
    /* HDR exposure multiplexing needs separate validation. Leave it unsupported
     * for a long request rather than silently programming a single-exposure mode.
     */
    if (hdr != 0 && requested_lines > ORIGINAL_MAX_LINES) return -ENOTSUP;

    uint32_t shift = 0;
    uint32_t lines = requested_lines;
    uint32_t frame_lines = requested_frame_lines;
    const uint32_t margin = original_library->exposure_addresses.margin;
    for (;;) {
        uint32_t factor = 1U << shift;
        lines = (requested_lines + factor - 1U) / factor;
        frame_lines = (uint32_t)(((uint64_t)requested_frame_lines + factor - 1U) / factor);
        if (frame_lines < lines + margin) frame_lines = lines + margin;
        if (lines <= ORIGINAL_MAX_LINES && frame_lines <= 65535U) break;
        if (++shift > MAX_SHIFT) return -ERANGE;
    }

    int result = original_fill(gain, digital_gain, lines, frame_lines, luma, hdr, setting);
    if (result < 0) return result;
    /* The exact selected ELF emits fourteen registers. Stop if the ABI/library
     * differs; do not extend an unverified result or replace its buffer pointer.
     */
    if (setting->size != 14 || setting->size + 3U > MAX_CALLER_ENTRIES
            || setting->addr_type != 2 || setting->data_type != 1
            || setting->regs[0].address != 0x0340 || setting->regs[1].address != 0x0341
            || setting->regs[2].address != 0x0202 || setting->regs[3].address != 0x0203) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "Unexpected original fill ABI; reject");
        return -EINVAL;
    }

    uint16_t count = setting->size;
    memmove(setting->regs + 2, setting->regs, count * sizeof(setting->regs[0]));
    /* Group hold is present in the original IMX230 library. Register 0x3028 and
     * the scaling relation are from the manufacturer's published IMX230 driver.
     * A zero shift on every short request also provides an explicit exit path.
     */
    setting->regs[0] = (struct ducati_reg){0x0104, 1, 0};
    setting->regs[1] = (struct ducati_reg){0x3028, (uint16_t)shift, 0};
    setting->regs[count + 2] = (struct ducati_reg){0x0104, 0, 0};
    setting->size = count + 3;
    /* Publish only the physical gain from the calculator, matched to the
     * exact analog/digital pair in this register program.
     * The old ISP's initial AEC stats can contain zero; never invent 1x.
     */
    pthread_mutex_lock(&gain_lock);
    memset(&last_gain_snapshot,0,sizeof(last_gain_snapshot));
    memset(&last_exposure_program,0,sizeof(last_exposure_program));
    int legacy_published=0;
    for(unsigned n=0;n<8;++n) {
        unsigned i=(gain_cursor+7-n)%8;
        if(gain_records[i].q8&&gain_records[i].analog==gain&&gain_records[i].digital==digital_gain) {
            if(!legacy_published) {
                last_matched_analog_code=gain;
                last_matched_digital_code=digital_gain;
                __atomic_store_n(&last_sensor_gain_q8,gain_records[i].q8,__ATOMIC_RELEASE);
                uint64_t components=((uint64_t)gain_records[i].analog_q8<<32)|gain_records[i].digital_q8;
                __atomic_store_n(&last_sensor_components,components,__ATOMIC_RELEASE);
                legacy_published=1;
            }
            if(gain_records[i].lines!=requested_lines)continue;
            struct timespec now;
            if(!clock_gettime(CLOCK_MONOTONIC,&now))last_gain_snapshot=(struct talkman_gain_snapshot){
                .version=1,.requested_q8=gain_records[i].requested_q8,
                .analog_q8=gain_records[i].analog_q8,.digital_q8=gain_records[i].digital_q8,
                .lines=requested_lines,.monotonic_us=(uint64_t)now.tv_sec*1000000u+now.tv_nsec/1000u};
            /* Do not infer exact integration from requested_lines: the
             * hardware shift rounds it up. Verify the original fill's bytes
             * after the group-hold prefix was added; no program is changed. */
            if(last_gain_snapshot.version==1&&setting->regs[2].value<=255&&
               setting->regs[3].value<=255&&setting->regs[4].value<=255&&
               setting->regs[5].value<=255&&
               ((uint32_t)setting->regs[2].value*256+setting->regs[3].value)==frame_lines&&
               ((uint32_t)setting->regs[4].value*256+setting->regs[5].value)==lines)
                last_exposure_program=(struct talkman_exposure_program){
                    .version=2,.coarse_lines=lines,.integration_shift=shift,
                    .frame_length=frame_lines,.gain=last_gain_snapshot};
            break;
        }
    }
    /* Do not feed a previously matched gain to color/LSC/gamma when the
     * newly accepted register pair differs and no calculator record matches.
     * An unmatched repeat of the same known pair keeps the old legacy path. */
    if(!legacy_published&&(gain!=last_matched_analog_code||digital_gain!=last_matched_digital_code)) {
        __atomic_store_n(&last_sensor_gain_q8,0,__ATOMIC_RELEASE);
        __atomic_store_n(&last_sensor_components,0,__ATOMIC_RELEASE);
    }
    if(last_exposure_program.version==2) {
        struct talkman_exposure_program_v3 *v=program_history+(program_cursor++%TALKMAN_PROGRAM_HISTORY_COUNT);
        memset(v,0,sizeof(*v));v->version=3;v->register_count=setting->size;v->program=last_exposure_program;
        memcpy(v->registers,setting->regs,setting->size*sizeof(v->registers[0]));
        if(program_count<TALKMAN_PROGRAM_HISTORY_COUNT)++program_count;
    }
    pthread_mutex_unlock(&gain_lock);
    if (shift > 0) __android_log_print(ANDROID_LOG_INFO, TAG,
            "fill requested_lines=%u requested_fll=%u shift=%u"
            " coarse=%u fll=%u effective_lines=%u entries=%u",
            requested_lines, requested_frame_lines, shift, lines, frame_lines,
            lines << shift, setting->size);
    return 0;
}

static int expected_library(struct ducati_sensor_lib *lib, uintptr_t base)
{
    if (lib == NULL || (uintptr_t)lib != base + 0x6008U) return 0;
    return strcmp(lib->slave.sensor, "mot_imx230") == 0
        && lib->slave.write_address == 0x20
        && lib->aec.max_linecount == ORIGINAL_MAX_LINES
        && lib->aec.max_gain == CLARK_MAX_TOTAL_GAIN && lib->aec.max_analog_gain == 8.0f
        && lib->exposure_addresses.integration == 0x0202
        && lib->exposure_addresses.gain == 0x0204
        && lib->exposure_addresses.margin == 20
        && lib->modes.count == 7
        && lib->modes.mode[0].width == 5344 && lib->modes.mode[0].height == 4016
        && lib->modes.mode[0].line_length == 6024 && lib->modes.mode[0].vt_clock == 600000000U
        && (uintptr_t)lib->exposure.calculate == base + 0x10e9U
        && (uintptr_t)lib->exposure.fill == base + 0x125dU
        && lib->group_on.size == 1 && lib->group_off.size == 1
        && lib->group_on.regs != NULL && lib->group_off.regs != NULL
        && lib->group_on.regs[0].address == 0x0104 && lib->group_on.regs[0].value == 1
        && lib->group_off.regs[0].address == 0x0104 && lib->group_off.regs[0].value == 0;
}

/* Program 0x3123 explicitly on each switch, including the modes without
 * phase data. The HFR descriptor has no DT 0x36 or PDAF grid. */
static int program_pdaf_bottom_lines(struct ducati_sensor_lib *lib, int all_routed_modes)
{
    enum { CLARK_MODES = 7, CLARK_HFR_MODE = 4, MAX_MODE_ENTRIES = 240 };
    static struct ducati_reg lab_modes[CLARK_MODES][MAX_MODE_ENTRIES + 1];
    if (lib->resolutions.count != CLARK_MODES)
        return -EINVAL;
    if (all_routed_modes) {
        const struct ducati_stream *stream = &lib->streams.stream[0];
        if (lib->csi.count != CLARK_MODES || lib->streams.count != 2 ||
                stream->vc_count != 2 || stream->vc[1].cid != 1 ||
                stream->vc[1].dt != 0x36 || stream->vc[1].decode != 2 ||
                stream->format[1] != 2)
            return -EINVAL;
    }
    for (unsigned i = 0; i < CLARK_MODES; ++i) {
        const int phase = all_routed_modes ? i != CLARK_HFR_MODE : i == 2;
        const struct ducati_setting *setting = &lib->resolutions.setting[i];
        if (!setting->regs || !setting->size || setting->size > MAX_MODE_ENTRIES ||
            setting->addr_type != 2 || setting->data_type != 1)
            return -EINVAL;
        int pd_grid = 0;
        for (unsigned j = 0; j < setting->size; ++j) {
            const struct ducati_reg *reg = &setting->regs[j];
            if (reg->address == 0x3123 || (reg->address == 0x0100 && reg->value != 0))
                return -EINVAL;
            if (reg->address == 0x3121)
                pd_grid = reg->value == 1;
        }
        if (phase && !pd_grid)
            return -EINVAL;
        if (all_routed_modes) {
            const struct ducati_csid_lut *lut = &lib->csi.mode[i].csid.lut;
            if (lib->modes.mode[i].pdaf != 0 ||
                    lut->count != (phase ? 3 : 2) ||
                    lut->vc[1].cid != 1 ||
                    lut->vc[1].dt != (phase ? 0x36 : 0x12) ||
                    lut->vc[1].decode != (phase ? 2 : 1))
                return -EINVAL;
        }
        memcpy(lab_modes[i], setting->regs, setting->size * sizeof(lab_modes[i][0]));
        lab_modes[i][setting->size] = (struct ducati_reg){0x3123, phase, 0};
    }
    for (unsigned i = 0; i < CLARK_MODES; ++i) {
        lib->resolutions.setting[i].regs = lab_modes[i];
        ++lib->resolutions.setting[i].size;
        if (all_routed_modes)
            lib->modes.mode[i].pdaf = i != CLARK_HFR_MODE;
    }
    return 0;
}

static int enable_pdaf_bottom_line(struct ducati_sensor_lib *lib)
{
    return program_pdaf_bottom_lines(lib, 0);
}

/* Lab probe for Clark's 16:9 non-HDR mode. Read both properties once, when
 * the sensor library is first opened in the daemon. */
static void enable_pdaf_probe(struct ducati_sensor_lib *lib, int probe, int bottom)
{
    if (!probe)
        return;
    struct ducati_mode_info *mode = &lib->modes.mode[2];
    const struct ducati_csid_lut *lut = &lib->csi.mode[2].csid.lut;
    if (mode->pdaf == 1) /* Already configured by pdafall. */
        return;
    if (mode->width != 5344 || (mode->height != 3006 && mode->height != 3008) ||
            mode->pdaf != 0 || lut->count != 3 || lut->vc[1].cid != 1 ||
            lut->vc[1].dt != 0x36 || lut->vc[1].decode != 2) {
        __android_log_print(ANDROID_LOG_WARN, TAG, "PDAF_PROBE descriptor mismatch");
        return;
    }
    int bottom_line = 0;
    if (bottom) {
        int result = enable_pdaf_bottom_line(lib);
        bottom_line = result == 0;
        __android_log_print(bottom_line ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, TAG,
                "PDAF_BOTTOM_LINE mode=2 reg=0x3123 value=1 table_result=%d", result);
    }
    mode->pdaf = 1;
    __android_log_print(ANDROID_LOG_INFO, TAG,
            "PDAF_PROBE mode=2 size=%ux%u cid=1 dt=0x36 register_program=%s",
            mode->width, mode->height, bottom_line ? "clark-3123" : "clark");
}

static void report_pdaf_modes(const struct ducati_sensor_lib *lib)
{
    for (unsigned i = 0; i < lib->modes.count; ++i) {
        const struct ducati_mode_info *mode = &lib->modes.mode[i];
        const struct ducati_setting *table = &lib->resolutions.setting[i];
        const struct ducati_csid_lut *lut = &lib->csi.mode[i].csid.lut;
        int pd_grid = -1, bottom = -1, cid = -1, decode = -1;
        if (table->regs && table->size <= 256) {
            for (unsigned j = 0; j < table->size; ++j) {
                if (table->regs[j].address == 0x3121)
                    pd_grid = table->regs[j].value;
                if (table->regs[j].address == 0x3123)
                    bottom = table->regs[j].value;
            }
        }
        for (unsigned j = 0; j < lut->count && j < 16; ++j) {
            if (lut->vc[j].dt == 0x36) {
                cid = lut->vc[j].cid;
                decode = lut->vc[j].decode;
            }
        }
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "PDAF2_TABLE mode=%u size=%ux%u supported=%u entries=%u"
                " reg3121=%d reg3123=%d dt36_cid=%d decode=%d",
                i, mode->width, mode->height, mode->pdaf, table->size,
                pd_grid, bottom, cid, decode);
    }
}

/* Experimental default-OFF: Windows 0AEACA05.dcc block 0x0005 (sensor
 * "override" block applied after idle init). 0x1B40..0x1B45 point the
 * sensor's lens link at actuator 0x7C register 0x05F0. 1 = whole block,
 * 2 = without 0x0011. persist.camera.talkman.lenslink */
static void apply_lens_link_block(struct ducati_sensor_lib *lib)
{
    enum { CAP = 512 };
    static struct ducati_reg regs[CAP];
    static const struct ducati_reg block[] = {
        {0x0011, 0x08, 0}, {0x1b04, 0x06, 0}, {0x1b40, 0x00, 0}, {0x1b41, 0x81, 0},
        {0x1b42, 0x7c, 0}, {0x1b44, 0x05, 0}, {0x1b45, 0xf0, 0},
    };
    char mode[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.lenslink", mode, "0");
    const int variant = (int)strtol(mode, NULL, 10);
    if (variant != 1 && variant != 2)
        return;
    if (lib->init.count < 1)
        return;
    struct ducati_setting s0 = lib->init.setting[0];
    const unsigned first = variant == 2 ? 1 : 0;
    const unsigned extra = sizeof(block) / sizeof(block[0]) - first;
    if (!s0.regs || !s0.size || s0.size + extra > CAP || s0.addr_type != 2 || s0.data_type != 1) {
        __android_log_print(ANDROID_LOG_WARN, TAG, "LENS_LINK reject size=%u", s0.size);
        return;
    }
    memcpy(regs, s0.regs, s0.size * sizeof(regs[0]));
    memcpy(regs + s0.size, block + first, extra * sizeof(regs[0]));
    s0.regs = regs;
    s0.size += extra;
    lib->init.setting[0] = s0;
    __android_log_print(ANDROID_LOG_INFO, TAG, "LENS_LINK variant=%d appended=%u init0=%u",
            variant, extra, s0.size);
}

/* Optional default-OFF PDAF sensor register / orientation overrides for phone
 * A/B testing. Runs last in initialize() so every existing ABI/geometry check
 * sees the untouched Clark/Windows tables, and preserves native_regs[] pointers
 * already registered with libtalkman_sensor_ack.so. */
static void apply_pdaf_sensor_overrides(struct ducati_sensor_lib *lib)
{
    enum { INIT0_CAP = 400, INIT1_CAP = 32, MODE_CAP = 256, MAX_MODES = 10 };
    static struct ducati_reg pdaf_init0_regs[INIT0_CAP];
    static struct ducati_reg pdaf_init1_regs[INIT1_CAP];
    static struct ducati_reg pdaf_mode_regs[MAX_MODES][MODE_CAP];

    char orient_str[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_PDAF_ORIENT_PROP, orient_str, "0");
    const int orient = talkman_pdaf_parse_orient(orient_str);
    const int dcc_regs = property_get_bool(TALKMAN_PDAF_DCCREGS_PROP, 0);
    const int no_clark = property_get_bool(TALKMAN_PDAF_NOCLARKREGS_PROP, 0);
    if (!orient && !dcc_regs && !no_clark)
        return;

    if (orient == TALKMAN_PDAF_ORIENT_SW)
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "PDAF_ORIENT mode=sw_only reg0101=unchanged bayer=%u(RGGB)",
                lib->output.bayer);

    const int orient_hw = orient == TALKMAN_PDAF_ORIENT_HW;
    if (dcc_regs || orient_hw) {
        int init0_ok = 0;
        unsigned init0_dcc = 0;
        if (lib->init.count >= 1) {
            struct ducati_setting s0 = lib->init.setting[0];
            if (s0.regs && s0.size && s0.size + TALKMAN_PDAF_DCC_BLOCK0_COUNT + 1 <= INIT0_CAP &&
                    s0.addr_type == 2 && s0.data_type == 1) {
                memcpy(pdaf_init0_regs, s0.regs, s0.size * sizeof(pdaf_init0_regs[0]));
                s0.regs = pdaf_init0_regs;
                if (!talkman_pdaf_apply_init0(&s0, INIT0_CAP, dcc_regs, orient_hw, &init0_dcc)) {
                    lib->init.setting[0] = s0;
                    init0_ok = 1;
                }
            }
        }
        unsigned modes_updated = 0;
        const unsigned count = lib->resolutions.count <= MAX_MODES ? lib->resolutions.count : MAX_MODES;
        for (unsigned i = 0; i < count; ++i) {
            struct ducati_setting *orig = &lib->resolutions.setting[i];
            if (!orig->regs || !orig->size || orig->size > MODE_CAP ||
                    orig->addr_type != 2 || orig->data_type != 1)
                continue;
            /* Keep HDR modes (Clark mode 5/6 with 0x3000=0x65) untouched for dcc_regs. */
            const int is_hdr = talkman_pdaf_find_reg(orig, 0x3000) == 0x65;
            const int apply_dcc_here = dcc_regs && !is_hdr;
            if (!apply_dcc_here && !orient_hw)
                continue;
            /* Native modes already had these regs merged inside native_regs[] so
             * their pointer identity for sensor_ack roi_tables stays intact. */
            if (talkman_pdaf_mode_already_patched(orig, apply_dcc_here, orient_hw)) {
                ++modes_updated;
                continue;
            }
            struct ducati_setting copy = *orig;
            memcpy(pdaf_mode_regs[i], orig->regs, orig->size * sizeof(pdaf_mode_regs[i][0]));
            copy.regs = pdaf_mode_regs[i];
            if (!talkman_pdaf_apply_mode_regs(&copy, MODE_CAP, apply_dcc_here, orient_hw)) {
                *orig = copy;
                ++modes_updated;
            }
        }
        if (orient_hw) {
            const uint32_t prev_bayer = lib->output.bayer;
            if (init0_ok)
                lib->output.bayer = TALKMAN_IMX230_BAYER_BGGR;
            __android_log_print(init0_ok ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, TAG,
                    "PDAF_ORIENT mode=hw reg0101=0x03 bayer=%u(%s) prev_bayer=%u init0=%d modes=%u",
                    lib->output.bayer,
                    lib->output.bayer == TALKMAN_IMX230_BAYER_BGGR ? "BGGR" : "UNCHANGED",
                    prev_bayer, init0_ok, modes_updated);
        }
        if (dcc_regs) {
            __android_log_print(init0_ok ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, TAG,
                    "PDAF_REG applied=dcc_block0 init0_ok=%d init0_added=%u modes_updated=%u"
                    " regs=3a27..3a2e,3000=64,3001=01,3004/50/a2=00,3013=00,6902=00,6914/15=01",
                    init0_ok, init0_dcc, modes_updated);
        }
    }

    if (no_clark) {
        int ok = 0;
        unsigned skipped = 0;
        uint16_t orig_size = 0, new_size = 0;
        if (lib->init.count >= 2) {
            struct ducati_setting s1 = lib->init.setting[1];
            orig_size = s1.size;
            if (s1.regs && s1.size && s1.size <= INIT1_CAP &&
                    s1.addr_type == 2 && s1.data_type == 1 &&
                    !talkman_pdaf_filter_init1(pdaf_init1_regs, INIT1_CAP, &s1, &new_size, &skipped)) {
                s1.regs = pdaf_init1_regs;
                s1.size = new_size;
                lib->init.setting[1] = s1;
                ok = 1;
            }
        }
        __android_log_print(ok ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, TAG,
                "PDAF_REG applied=noclark_31a4_ae ok=%d skipped=%u init1=%u->%u",
                ok, skipped, orig_size, new_size);
    }
}

static void initialize(void)
{
    original_handle = dlopen(ORIGINAL_PATH, RTLD_NOW | RTLD_LOCAL);
    if (original_handle == NULL) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "dlopen original failed: %s", dlerror());
        return;
    }
    struct ducati_sensor_lib *(*open_original)(void) =
            (struct ducati_sensor_lib *(*)(void))dlsym(original_handle, "sensor_open_lib");
    if (open_original == NULL) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "Original sensor_open_lib missing");
        return;
    }
    if ((void *)open_original == (void *)sensor_open_lib) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "Original path resolved to wrapper; reject recursion");
        return;
    }
    original_library = open_original();
    Dl_info info;
    memset(&info, 0, sizeof(info));
    if (!dladdr((void *)open_original, &info)
            || !expected_library(original_library, (uintptr_t)info.dli_fbase)) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "ABI validation failed; original unchanged");
        return;
    }
    /* E6 (LUKA 29): Hill flash library. Default off; needs the variant kernel
     * (msm_flash_hill.c exports /sys/module/msm_flash/parameters/hill_stage). */
    if (property_get_bool("persist.vendor.camera.talkman.re16.hillflash", false)) {
        if (access("/sys/module/msm_flash/parameters/hill_stage", R_OK) != 0
                || memcmp(original_library->slave.flash, "sky81296", sizeof("sky81296")) != 0) {
            __android_log_print(ANDROID_LOG_ERROR, TAG,
                    "TALKMAN_HILL_VENDOR variant kernel or Clark flash name unavailable; flash_name unchanged");
        } else {
            memset(original_library->slave.flash, 0, sizeof(original_library->slave.flash));
            memcpy(original_library->slave.flash, "hill", sizeof("hill"));
            __android_log_print(ANDROID_LOG_INFO, TAG, "TALKMAN_HILL_VENDOR flash_name=hill");
        }
    }
    /* Windows SMIApp mode query 0x4038a8 returns zero for normal preview. */
    if (property_get_bool("persist.vendor.camera.talkman.re16.winstartdrop", false)) {
        original_library->frame_skip = 0;
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "RE16_WIN_START_DROP sensor=rear frames=%u", original_library->frame_skip);
    }
    char pdafall[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.pdafall", pdafall, "0");
    if (strcmp(pdafall, "1") == 0) {
        int result = program_pdaf_bottom_lines(original_library, 1);
        __android_log_print(result ? ANDROID_LOG_WARN : ANDROID_LOG_INFO, TAG,
                "PDAFALL_TABLE rc=%d phase_mask=0x%x hfr_mode=4",
                result, result ? 0 : 0x6f);
    }
    char enabled[PROPERTY_VALUE_MAX];
    property_get(ENABLE_PROPERTY, enabled, "1");
    int longexp = strcmp(enabled, "1") == 0;
    char split[PROPERTY_VALUE_MAX];
    property_get(GAIN_SPLIT_PROPERTY, split, "0");
    int enable_split = strcmp(split, "1") == 0;
    const int probe = property_get_bool("persist.camera.talkman.pdafprobe", 0);
    const int diag = property_get_bool("persist.camera.talkman.pdafdiag", 0);
    const int bottom = (probe || diag) &&
            property_get_bool("persist.camera.talkman.pdafbottom", 0);
    if (diag)
        __android_log_print(ANDROID_LOG_INFO, TAG,
                "PDAF2_INIT probe=%d bottom=%d observe=%d native=%d",
                probe, bottom, property_get_bool("persist.camera.talkman.pdaf", 0),
                property_get_bool("persist.camera.pdaf.enable", 0));
    char re16_native_val[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_RE16_NATIVE_MODES_PROP, re16_native_val, "0");
    const int native = talkman_re16_nativemodes_parse(re16_native_val) > 0 ||
            property_get_bool(TALKMAN_NATIVE_MODES_PROP, 0);
    char pdaf_orient[PROPERTY_VALUE_MAX];
    property_get(TALKMAN_PDAF_ORIENT_PROP, pdaf_orient, "0");
    const int pdaf_reg_overrides =
            talkman_pdaf_parse_orient(pdaf_orient) != TALKMAN_PDAF_ORIENT_OFF ||
            property_get_bool(TALKMAN_PDAF_DCCREGS_PROP, 0) ||
            property_get_bool(TALKMAN_PDAF_NOCLARKREGS_PROP, 0);
    if (!longexp && !enable_split && !probe && !diag && !native && !pdaf_reg_overrides) {
        __android_log_print(ANDROID_LOG_INFO, TAG, "Disabled; return original unchanged");
        return;
    }
    original_calculate = original_library->exposure.calculate;
    windows_gain_split = enable_split;
    if (!longexp) {
        if (windows_gain_split)
            original_library->exposure.calculate = calculate_split_gain;
        enable_pdaf_probe(original_library, probe, bottom);
        if (diag)
            report_pdaf_modes(original_library);
        if (native) {
            talkman_apply_windows_geometry(original_library);
            talkman_winmodes_install(original_library, (uintptr_t)info.dli_fbase);
        }
        apply_lens_link_block(original_library);
        apply_pdaf_sensor_overrides(original_library);
        return;
    }
    original_fill = original_library->exposure.fill;
    original_library->exposure.calculate = calculate_actual_gain;
    char geometry[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.windowsgeometry", geometry, "0");
    if (native || strcmp(geometry, "1") == 0) {
        int result = talkman_apply_windows_geometry(original_library);
        __android_log_print(result ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, TAG,
                "Windows sensor geometry result=%d max=%ux%u physicalOriginY=136",
                result, original_library->pixel_array.width, original_library->pixel_array.height);
    }
    enable_pdaf_probe(original_library, probe, bottom);
    if (diag)
        report_pdaf_modes(original_library);
    original_library->exposure.fill = fill_long_exposure;
    /* The calculate function preserves a uint32 line_count unchanged, and the
     * proven caller preserves it to fill. This cap must NEVER change alone.
     */
    original_library->aec.max_linecount = EXPERIMENTAL_MAX_LINES;
    __android_log_print(ANDROID_LOG_WARN, TAG,
            "Enabled max_linecount=%u; validated 21MP exposures through4s",
            EXPERIMENTAL_MAX_LINES);
    talkman_winmodes_install(original_library, (uintptr_t)info.dli_fbase);
    apply_lens_link_block(original_library);
    apply_pdaf_sensor_overrides(original_library);
}

__attribute__((visibility("default"))) void *sensor_open_lib(void)
{
    pthread_once(&initialize_once, initialize);
    return original_library;
}
