/* Lumia 950 front Ducati SMIA sensor, original module MODEL_ID 0x2140.
 * Register programming is extracted from stock 0A214000/1 DCC, not from
 * OV5693/IMX214. ARM32 Clark Sensor SDK layout is explicit and asserted.
 *
 * CSI2 RAW10 and original DPCM modes have been checked on RM-1104. The
 * explicitly named OV5693 chromatix are provisional ISP tuning,
 * not a claim that Ducati is an OV5693 or that Nokia IQ was converted.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <cutils/properties.h>
#include <log/log.h>
#include "ducati_clark_abi.h"
#include "ducati_dcc_tables.h"
#include "../imx230_long_exposure/gain_snapshot.h"

#define COUNT(a) ((uint16_t)(sizeof(a) / sizeof((a)[0])))
#define WORD_ADDR 2
#define BYTE_DATA 1
#define DUCATI_MCLK 9600000U
#define DUCATI_LINE_LENGTH 2750U
#define DUCATI_EXPOSURE_MARGIN 9U
/* Original Windows AE asks up to 2x digital (16x total). Live RM-1104 18Nov:
 * 0x0200 produced an all-black RAW (field is 9 bits), 0x0100..0x01C0 linear;
 * 0x01FF (1.996x) is the largest representable value. */
#define DUCATI_MAX_SENSOR_DIGITAL 511U

static struct ducati_sensor_lib sensor;
static int initialized;
static bool windows_gain;
static uint32_t measured_gain;
static uint32_t measured_digital = 256U; /* sensor digital gain (0x020E..0x0215) of the same program, Q8 */
static pthread_mutex_t snapshot_lock=PTHREAD_MUTEX_INITIALIZER;
static struct talkman_gain_snapshot last_snapshot;
static struct talkman_exposure_program last_program;
static struct talkman_exposure_program_v3 program_history[TALKMAN_PROGRAM_HISTORY_COUNT];
static unsigned program_cursor,program_count;
__attribute__((visibility("default"))) int talkman_ducati_exposure_program_v3(unsigned index,struct talkman_exposure_program_v3 *out)
{
    if(!out)return -EINVAL;
    memset(out,0,sizeof(*out));pthread_mutex_lock(&snapshot_lock);
    if(index<program_count)*out=program_history[(program_cursor+TALKMAN_PROGRAM_HISTORY_COUNT-1-index)%TALKMAN_PROGRAM_HISTORY_COUNT];
    pthread_mutex_unlock(&snapshot_lock);return out->version==3?0:-ENODATA;
}

__attribute__((visibility("default"))) int talkman_ducati_exposure_program_v2(struct talkman_exposure_program *out)
{
    if(!out)return -EINVAL;
    pthread_mutex_lock(&snapshot_lock);*out=last_program;pthread_mutex_unlock(&snapshot_lock);
    return out->version==2?0:-ENODATA;
}
__attribute__((visibility("default"))) int talkman_ducati_gain_snapshot_v1(struct talkman_gain_snapshot *out)
{
    if(!out)return -EINVAL;
    pthread_mutex_lock(&snapshot_lock);*out=last_snapshot;pthread_mutex_unlock(&snapshot_lock);
    return out->version==1?0:-ENODATA;
}
__attribute__((visibility("default"))) uint32_t talkman_ducati_gain_q8(void)
{
    return __atomic_load_n(&measured_gain,__ATOMIC_ACQUIRE);
}
__attribute__((visibility("default"))) uint64_t talkman_ducati_components_q8(void)
{
    /* Analog and sensor digital gain of the last program actually returned to the
     * sensor caller. Since the Windows SMIA split (R08) the front residual is a
     * real pre-RAW sensor digital gain; reporting a fixed 256 made every consumer
     * comparing gains with the original Windows 3A (gamma, colour, LSC) decline. */
    uint32_t analog=talkman_ducati_gain_q8();
    uint32_t digital=__atomic_load_n(&measured_digital,__ATOMIC_ACQUIRE);
    return analog?((uint64_t)analog<<32)|digital:0;
}
static struct ducati_reg start_regs[] = {{0x0100, 1, 0}};
static struct ducati_reg stop_regs[] = {{0x0100, 0, 0}};
static struct ducati_reg group_on_regs[] = {{0x0104, 1, 0}};
static struct ducati_reg group_off_regs[] = {{0x0104, 0, 0}};
/* SMIA EXTCLK_FREQUENCY_MHZ is unsigned Q8.8: 9.6 MHz rounds to 0x099a.
 * The measured cold 0x0600 describes the reset default, not the AP MCLK.
 */
static struct ducati_reg initial_controls[] = {
    {0x0114, 1, 0}, {0x0136, 0x09, 0}, {0x0137, 0x9a, 0},
    {0x0101, 0, 0},
    {0x0202, 0, 0}, {0x0203, 0x80, 0},
    {0x0204, 0, 0}, {0x0205, 0, 0},
    {0x020e, 1, 0}, {0x020f, 0, 0},
    {0x0210, 1, 0}, {0x0211, 0, 0},
    {0x0212, 1, 0}, {0x0213, 0, 0},
    {0x0214, 1, 0}, {0x0215, 0, 0},
};
static struct ducati_reg mode_regs[8][52];

static struct ducati_setting setting(struct ducati_reg *regs, uint16_t count)
{
    struct ducati_setting value = {0};
    value.regs = regs;
    value.size = count;
    value.addr_type = WORD_ADDR;
    value.data_type = BYTE_DATA;
    return value;
}

static unsigned int property_number(const char *key, unsigned int fallback)
{
    char value[PROPERTY_VALUE_MAX];
    if (property_get(key, value, "") <= 0)
        return fallback;
    char *end;
    unsigned long result = strtoul(value, &end, 0);
    return *end ? fallback : (unsigned int)result;
}

static int calculate_exposure(float gain, uint32_t lines, struct ducati_exposure *out)
{
    if (!out || !(gain >= 1.0f))
        return -EINVAL;
    /* Live SMIA: m0=0,c0=256,m1=-1,c1=256; code min0/max240/step16.
     * Windows parity (18Nov): the original Windows AE never requests front
     * analog above 2048/256 (8x) and hands the rest as DigitalGain, which the
     * original SMIA++ driver writes to sensor 0x020E..0x0215 (pre-RAW). The
     * original Motorola calculate uses the same split (analog cap 8x, residual
     * truncated to sensor digital 8.8, ISP 1.0). Analog code quantization is
     * the unchanged floor-to-step16 in the default path.
     */
    float analog_request = gain > 8.0f ? 8.0f : gain;
    uint32_t code = ((uint32_t)(256.0f - 256.0f / analog_request)) & ~15U;
    if (code > 224U) code = 224U;
    float actual = 256.0f / (256.0f - (float)code);
    float residual = gain / actual;
    uint32_t digital = (uint32_t)(residual * 256.0f);
    if (windows_gain && gain <= 16.0f) {
        /* Windows SMIA at 0x412ea0 compensates DG using a truncated AG Q8.
         * Clark supplies a total gain, so retain the port's 8x analog split. */
        uint32_t total_q8 = (uint32_t)(gain * 256.0f);
        uint32_t analog_q8 = total_q8 > 2048U ? 2048U : total_q8;
        uint32_t requested_digital_q8 = total_q8 * 256U / analog_q8;
        code = ((analog_q8 - 256U) * 256U / analog_q8) & ~15U;
        uint32_t actual_analog_q8 = 65536U / (256U - code);
        digital = analog_q8 * requested_digital_q8 / actual_analog_q8;
        actual = 256.0f / (256.0f - (float)code);
        residual = gain / actual;
    }
    if (digital < 256U) digital = 256U;
    if (digital > DUCATI_MAX_SENSOR_DIGITAL) digital = DUCATI_MAX_SENSOR_DIGITAL;
    out->register_gain = code;
    out->line_count = lines > 65526U ? 65526U : lines;
    out->sensor_digital_gain = digital;
    out->sensor_real_gain = actual;
    out->sensor_real_digital_gain = (float)digital / 256.0f;
    out->digital_gain = digital == 256U ? residual : gain / (actual * out->sensor_real_digital_gain);
    if (out->digital_gain < 1.0f) out->digital_gain = 1.0f;
    return 0;
}

static int fill_exposure(uint32_t gain, uint32_t digital_gain, uint32_t lines,
        uint32_t frame_length, int32_t luma, uint32_t hdr,
        struct ducati_setting *out)
{
    (void)luma; (void)hdr;
    if (!out || !out->regs) return -EINVAL;
    if (lines > 65526U) lines = 65526U;
    if (frame_length < lines + DUCATI_EXPOSURE_MARGIN)
        frame_length = lines + DUCATI_EXPOSURE_MARGIN;
    if (frame_length > 65535U) frame_length = 65535U;
    if (gain > 240U) gain = 240U;
    gain &= ~15U;
    if (digital_gain < 256U) digital_gain = 256U;
    if (digital_gain > DUCATI_MAX_SENSOR_DIGITAL) digital_gain = DUCATI_MAX_SENSOR_DIGITAL;
    const uint16_t dh = (uint16_t)(digital_gain >> 8), dl = (uint16_t)(digital_gain & 255U);
    struct ducati_reg writes[] = {
        {0x0104, 1, 0},
        {0x0340, (uint16_t)(frame_length >> 8), 0},
        {0x0341, (uint16_t)(frame_length & 255U), 0},
        {0x0202, (uint16_t)(lines >> 8), 0},
        {0x0203, (uint16_t)(lines & 255U), 0},
        {0x0204, 0, 0}, {0x0205, (uint16_t)gain, 0},
        {0x020e, dh, 0}, {0x020f, dl, 0}, {0x0210, dh, 0}, {0x0211, dl, 0},
        {0x0212, dh, 0}, {0x0213, dl, 0}, {0x0214, dh, 0}, {0x0215, dl, 0},
        {0x0104, 0, 0},
    };
    memcpy(out->regs, writes, sizeof(writes));
    *out = setting(out->regs, COUNT(writes));
    /* Gain in the exact register program returned to the real sensor caller.
     * SMIA coefficients and quantization are unchanged above.
     */
    __atomic_store_n(&measured_digital,digital_gain,__ATOMIC_RELEASE);
    __atomic_store_n(&measured_gain,65536U/(256U-gain),__ATOMIC_RELEASE);
    struct timespec now;
    if(!clock_gettime(CLOCK_MONOTONIC,&now)) {
        pthread_mutex_lock(&snapshot_lock);
        last_snapshot=(struct talkman_gain_snapshot){.version=1,.analog_q8=65536U/(256U-gain),
            .digital_q8=digital_gain,.lines=lines,.monotonic_us=(uint64_t)now.tv_sec*1000000u+now.tv_nsec/1000u};
        last_program=(struct talkman_exposure_program){.version=2,
            .coarse_lines=(uint32_t)out->regs[3].value*256U+out->regs[4].value,
            .frame_length=(uint32_t)out->regs[1].value*256U+out->regs[2].value,
            .gain=last_snapshot};
        struct talkman_exposure_program_v3 *v=program_history+(program_cursor++%TALKMAN_PROGRAM_HISTORY_COUNT);
        memset(v,0,sizeof(*v));v->version=3;v->register_count=out->size;v->program=last_program;
        memcpy(v->registers,out->regs,out->size*sizeof(v->registers[0]));
        if(program_count<TALKMAN_PROGRAM_HISTORY_COUNT)++program_count;
        pthread_mutex_unlock(&snapshot_lock);
    }
    return 0;
}

static void initialize(void)
{
    windows_gain = property_get_bool("persist.camera.talkman.winfrontgain", false);
    if (windows_gain)
        ALOGI("WIN_FRONT_GAIN enabled: SMIA Q8, AG <= 8x, DG <= 0x01ff");
    const unsigned int lane_assign = property_number("persist.camera.ducati.lanes", 0x4320);
    const unsigned int lane_mask = property_number("persist.camera.ducati.mask", 0x7);
    const unsigned int settle = property_number("persist.camera.ducati.settle", 0x1b);
    const unsigned int dpcm = property_number("persist.camera.ducati.dpcm", 1);
    const unsigned int count = dpcm ? 8U : 4U;
    struct ducati_reg *original_modes[8] = {
        ducati_dcc_mode_0, ducati_dcc_mode_1, ducati_dcc_mode_2, ducati_dcc_mode_3,
        ducati_dcc_mode_4, ducati_dcc_mode_5, ducati_dcc_mode_6, ducati_dcc_mode_7,
    };
    /* 2084 is measured cold FLL. Binned 1211 gives 29.98fps, above measured
     * minFrameBlanking22 + height972 and below 16-bit FLL maximum.
     * DPCM full-frame2037 gives 29.99fps at168MHz; other DPCM modes1513.
     */
    const uint16_t width[8] = {2592,2592,1296,1296,2592,2592,1296,1296};
    const uint16_t height[8] = {1944,1456,972,728,1944,1456,972,728};
    const uint16_t frame_length[8] = {2084,2084,1211,1211,2037,1513,1513,1513};
    const uint32_t clock[8] = {99840000,99840000,99840000,99840000,
                              168000000,124800000,124800000,124800000};
    memset(&sensor, 0, sizeof(sensor));
    strcpy(sensor.slave.sensor, "ducati");
    sensor.slave.camera_id = 1;
    sensor.slave.write_address = 0x20;
    sensor.slave.i2c_freq_mode = 0;
    sensor.slave.address_type = WORD_ADDR;
    sensor.slave.id_register = 0;
    sensor.slave.id_value = 0x2140;
    sensor.slave.id_mask = 0xffff;
    sensor.slave.init_params_valid = 1;
    sensor.slave.modes_supported = 1;
    sensor.slave.position = 1;
    // Test the 180-degree mount correction without changing the SMIA Bayer phase.
    const bool front_orient =
        property_get_bool("persist.vendor.camera.talkman.re16.frontorient", false);
    sensor.slave.mount_angle = front_orient ? 270 : 90;
    if (front_orient)
        ALOGI("FRONT_ORIENT: Ducati mount angle=%u", sensor.slave.mount_angle);
    sensor.slave.flash_supported = 0;
    sensor.slave.power.up[0] = (struct ducati_power){.type=1,.value=0,.config=0,.delay=1};
    sensor.slave.power.up[1] = (struct ducati_power){.type=2,.value=2,.config=1,.delay=5};
    sensor.slave.power.up[2] = (struct ducati_power){.type=0,.value=0,.config=DUCATI_MCLK,.delay=5};
    sensor.slave.power.up[3] = (struct ducati_power){.type=1,.value=0,.config=2,.delay=20};
    sensor.slave.power.up_count = 4;
    sensor.slave.power.down[0] = (struct ducati_power){.type=1,.value=0,.config=0,.delay=1};
    sensor.slave.power.down[1] = (struct ducati_power){.type=0,.value=0,.config=0,.delay=1};
    sensor.slave.power.down[2] = (struct ducati_power){.type=2,.value=2,.config=0,.delay=1};
    sensor.slave.power.down_count = 3;
    /* Live SMIA pixel order0 is GRBG. Clark's GRBG enum is2, not SMIA0. */
    sensor.output = (struct ducati_output){.format=0,.connection=1,.bits=1,.bayer=2};
    sensor.output_addresses = (struct ducati_output_addresses){0x034c,0x034e,0x0342,0x0340};
    sensor.exposure_addresses = (struct ducati_exposure_addresses){0x0202,0x0204,9,0};
    sensor.aec = (struct ducati_aec){1.0f,16.0f,16.0f,65526U};
    sensor.frame_skip = 3;
    /* Windows SMIApp mode query 0x4038a8 returns zero for normal preview. */
    if (property_get_bool("persist.vendor.camera.talkman.re16.winstartdrop", false)) {
        sensor.frame_skip = 0;
        ALOGI("RE16_WIN_START_DROP sensor=front frames=%u", sensor.frame_skip);
    }
    sensor.pipeline_delay = 2;
    /* Microsoft specifies front F2.4. Remaining optical fields are unknown
     * here and remain zero instead of copied rear/OV5693 metadata.
     */
    sensor.lens.f_number = 2.4f;
    sensor.lens.sensing_method = 2;
    sensor.pixel_array = (struct ducati_pixel_array){2592,1944,4,4,4,4};
    sensor.color = (struct ducati_color){1023,64,64,64,64,0};
    sensor.streams.stream[0].vc_count = 1;
    sensor.streams.stream[0].vc[0] = (struct ducati_vc){0,0x2b,2};
    sensor.streams.stream[0].format[0] = 0;
    sensor.streams.count = 1;
    sensor.start = setting(start_regs, COUNT(start_regs));
    sensor.stop = setting(stop_regs, COUNT(stop_regs));
    sensor.group_on = setting(group_on_regs, COUNT(group_on_regs));
    sensor.group_off = setting(group_off_regs, COUNT(group_off_regs));
    sensor.init.setting[0] = setting(ducati_dcc_init, COUNT(ducati_dcc_init));
    sensor.init.setting[0].delay = 20;
    sensor.init.setting[1] = setting(initial_controls, COUNT(initial_controls));
    sensor.init.count = 2;
    sensor.sequence = (struct ducati_resolution_sequence){{0,2,4,5,6,3,1},7,0};
    for (unsigned int i=0; i<count; ++i) {
        float nominal_fps = (float)clock[i] /
                ((float)DUCATI_LINE_LENGTH * frame_length[i]);
        /* Integer FLL makes the stock30fps modes29.98..29.99fps. Clark's
         * picker compares the requested30 literally and otherwise falls
         * back to mode0(17.42fps). Use the conventional nominal30 only
         * within0.1%; actual timing registers and clocks stay unchanged.
         */
        if (nominal_fps >= 29.97f && nominal_fps <= 30.0f)
            nominal_fps = 30.0f;
        memcpy(mode_regs[i], original_modes[i], 49U * sizeof(struct ducati_reg));
        mode_regs[i][49] = (struct ducati_reg){0x0340,frame_length[i] >> 8,0};
        mode_regs[i][50] = (struct ducati_reg){0x0341,frame_length[i] & 255U,0};
        mode_regs[i][51] = (struct ducati_reg){0x0114,1,0};
        sensor.resolutions.setting[i] = setting(mode_regs[i], 52);
        sensor.modes.mode[i] = (struct ducati_mode_info){
            .width=width[i], .height=height[i], .line_length=DUCATI_LINE_LENGTH,
            .frame_length=frame_length[i], .vt_clock=clock[i], .output_clock=clock[i],
            .binning=(i%4>=2 ? 2 : 1), .min_fps=5.0f,
            .max_fps=nominal_fps,
            .mode=1, .scale=1.0f,
        };
        sensor.csi.mode[i].csid.lanes = 2;
        sensor.csi.mode[i].csid.lane_assign = lane_assign;
        sensor.csi.mode[i].csid.phy = 2;
        sensor.csi.mode[i].csid.lut.count = 1;
        sensor.csi.mode[i].csid.lut.vc[0] = (struct ducati_vc){0,(i<4?0x2b:0x30),(i<4?2:5)};
        sensor.csi.mode[i].phy = (struct ducati_csiphy){.lanes=2,.settle=settle,
            .lane_mask=lane_mask,.combo=0,.csid=2,.clock=0};
        const char *names[11] = {
            "libchromatix_ov5693_common.so", "libchromatix_ov5693_snapshot.so",
            "libchromatix_ov5693_snapshot.so", "libchromatix_ov5693_video.so",
            "libchromatix_ov5693_snapshot.so", "libchromatix_ov5693_cpp_preview.so",
            "libchromatix_ov5693_cpp_snapshot.so", 0,
            "libchromatix_ov5693_cpp_video.so", "libchromatix_ov5693_cpp_liveshot.so",
            "libchromatix_ov5693_postproc.so",
        };
        memcpy(sensor.chromatix.mode[i].name,names,sizeof(names));
    }
    sensor.resolutions.count = count;
    sensor.modes.count = count;
    sensor.csi.count = count;
    sensor.crops.count = count;
    sensor.chromatix.count = count;
    sensor.exposure.calculate = calculate_exposure;
    sensor.exposure.fill = fill_exposure;
    ALOGW("Ducati original SMIA sensor: mclk9.6MHz, %u modes, "
          "CSI2 lanes0x%x mask0x%x settle0x%x; provisional OV5693 ISP tuning",
          count,lane_assign,lane_mask,settle);
}

__attribute__((visibility("default"))) void *sensor_open_lib(void)
{
    if (!initialized) { initialize(); initialized=1; }
    return &sensor;
}
