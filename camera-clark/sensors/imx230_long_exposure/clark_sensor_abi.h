/* Minimal ARM32 Sensor SDK ABI reconstructed from the selected Clark ELF.
 * This is not the incompatible pointer-based 2015 sensor_lib.h and not the
 * 2017 SDK with a single 32-byte slave name. Only fields used here are named.
 * All offsets below are checked at compile time and separately against the
 * actual mot_imx230 ELF. Unused vendor extensions remain zero.
 */
#ifndef DUCATI_CLARK_ABI_H
#define DUCATI_CLARK_ABI_H
#include <stdint.h>
#include <stddef.h>

struct ducati_reg { uint16_t address, value; uint32_t delay; };
struct ducati_setting {
    struct ducati_reg *regs;
    uint16_t size, padding;
    uint32_t addr_type, data_type;
    uint16_t delay, padding2;
};
struct ducati_power {
    uint32_t type;
    uint16_t value, padding;
    uint32_t config;
    uint16_t delay, padding2;
    uint32_t data[10];
};
struct ducati_power_array {
    struct ducati_power up[12];
    struct ducati_power *up_ptr;
    uint16_t up_count, padding;
    struct ducati_power down[12];
    struct ducati_power *down_ptr;
    uint16_t down_count, padding2;
};
struct ducati_slave {
    char sensor[32], eeprom[32], actuator[32], ois[32], flash[32];
    uint32_t camera_id;
    uint16_t write_address, padding;
    uint32_t i2c_freq_mode, address_type;
    uint16_t id_register, id_value, id_mask, padding2;
    struct ducati_power_array power;
    uint8_t init_params_valid, padding3[3];
    uint32_t modes_supported, position, mount_angle;
    uint8_t flash_supported, padding4[3];
};
struct ducati_output { uint32_t format, connection, bits, bayer; };
struct ducati_output_addresses { uint16_t width, height, line_length, frame_length; };
struct ducati_exposure_addresses { uint16_t integration, gain, margin, padding; };
struct ducati_aec { float min_gain, max_gain, max_analog_gain; uint32_t max_linecount; };
struct ducati_lens {
    float focal_length, pixel_size, f_number, total_focus_distance;
    float horizontal_view_angle, vertical_view_angle, um_per_dac;
    int32_t dac_offset;
    uint32_t near_end_distance, sensing_method;
    float crop_factor;
};
struct ducati_pixel_array {
    uint32_t width, height;
    uint16_t left_dummy, right_dummy, top_dummy, bottom_dummy;
};
struct ducati_color { uint16_t white, r, gr, gb, b, padding; };
struct ducati_vc { uint8_t cid, dt, decode; };
struct ducati_stream {
    uint16_t vc_count;
    struct ducati_vc vc[5];
    uint8_t padding[3];
    uint32_t format[5];
};
struct ducati_stream_array { struct ducati_stream stream[5]; uint16_t count, padding; };
struct ducati_settings_array { struct ducati_setting setting[10]; uint32_t count; };
struct ducati_resolution_sequence { uint32_t stage[7]; uint16_t count, padding; };
struct ducati_mode_info {
    uint16_t width, height, line_length, frame_length;
    uint32_t vt_clock, output_clock;
    uint16_t binning, padding;
    float min_fps, max_fps;
    uint32_t mode, x_offset, y_offset;
    float scale;
    uint32_t pdaf, vendor_aux[2];
};
struct ducati_modes { struct ducati_mode_info mode[10]; uint16_t count, padding; };
struct ducati_csid_lut { uint8_t count; struct ducati_vc vc[16]; uint8_t padding[3]; uint32_t pointers[16]; };
struct ducati_csid { uint8_t lanes, padding; uint16_t lane_assign; uint8_t phy, padding2[3]; uint32_t clock; struct ducati_csid_lut lut; };
struct ducati_csiphy { uint8_t lanes, settle; uint16_t lane_mask; uint8_t combo, csid, padding[2]; uint32_t clock; };
struct ducati_csi { struct ducati_csid csid; struct ducati_csiphy phy; };
struct ducati_csi_array { struct ducati_csi mode[10]; uint16_t count, padding; };
struct ducati_crop { uint16_t top, bottom, left, right; };
struct ducati_crops { struct ducati_crop mode[10]; uint16_t count, padding; };
/* Eleven independent tuning names in Clark, not the 6-name legacy struct. */
struct ducati_chromatix { const char *name[11]; };
struct ducati_chromatix_array { struct ducati_chromatix mode[10]; uint16_t count, padding; };
struct ducati_exposure {
    uint32_t register_gain, line_count, sensor_digital_gain;
    float sensor_real_gain, sensor_real_digital_gain, digital_gain;
};
struct ducati_exposure_functions {
    int (*calculate)(float, uint32_t, struct ducati_exposure *);
    int (*fill)(uint32_t, uint32_t, uint32_t, uint32_t, int32_t, uint32_t, struct ducati_setting *);
};
struct ducati_sensor_lib {
    struct ducati_slave slave;                         /* 0000 */
    struct ducati_output output;                       /* 061c */
    struct ducati_output_addresses output_addresses;   /* 062c */
    struct ducati_exposure_addresses exposure_addresses;/* 0634 */
    struct ducati_aec aec;                             /* 063c */
    uint16_t frame_skip, hdr_frame_skip;                /* 064c */
    uint32_t pipeline_delay;                           /* 0650 */
    struct ducati_lens lens;                           /* 0654 */
    struct ducati_pixel_array pixel_array;             /* 0680 */
    struct ducati_color color;                         /* 0690 */
    struct ducati_stream_array streams;                /* 069c */
    struct ducati_setting start, stop, group_on, group_off; /* 0768 */
    uint8_t unused_test_pattern_and_effects[0x300];
    struct ducati_settings_array init;                 /* 0ab8 */
    struct ducati_settings_array resolutions;          /* 0b84 */
    struct ducati_resolution_sequence sequence;        /* 0c50 */
    struct ducati_modes modes;                        /* 0c70 */
    struct ducati_csi_array csi;                       /* 0ea4 */
    struct ducati_crops crops;                         /* 1420 */
    struct ducati_chromatix_array chromatix;            /* 1474 */
    struct ducati_exposure_functions exposure;         /* 1630 */
    uint8_t unused_vendor_tail[0x1900 - 0x1638];
};

#define DUCATI_OFFSET(field, value) _Static_assert(offsetof(struct ducati_sensor_lib, field) == (value), #field " incompatible Clark offset")
_Static_assert(sizeof(void *) == 4, "Clark sensor ABI is ARM32 only");
_Static_assert(sizeof(struct ducati_reg) == 8, "reg ABI");
_Static_assert(sizeof(struct ducati_setting) == 20, "setting ABI");
_Static_assert(sizeof(struct ducati_power) == 56, "power ABI");
_Static_assert(sizeof(struct ducati_slave) == 0x61c, "slave ABI");
_Static_assert(offsetof(struct ducati_slave, write_address) == 0xa4, "slave address ABI");
_Static_assert(offsetof(struct ducati_slave, power.up_count) == 0x35c, "power size ABI");
_Static_assert(sizeof(struct ducati_mode_info) == 56, "mode ABI");
_Static_assert(sizeof(struct ducati_csi) == 140, "CSI ABI");
_Static_assert(sizeof(struct ducati_exposure) == 24, "exposure callback ABI");
DUCATI_OFFSET(output, 0x61c);
DUCATI_OFFSET(output_addresses, 0x62c);
DUCATI_OFFSET(exposure_addresses, 0x634);
DUCATI_OFFSET(aec, 0x63c);
DUCATI_OFFSET(frame_skip, 0x64c);
DUCATI_OFFSET(lens, 0x654);
DUCATI_OFFSET(pixel_array, 0x680);
DUCATI_OFFSET(streams, 0x69c);
DUCATI_OFFSET(start, 0x768);
DUCATI_OFFSET(init, 0xab8);
DUCATI_OFFSET(resolutions, 0xb84);
DUCATI_OFFSET(sequence, 0xc50);
DUCATI_OFFSET(modes, 0xc70);
DUCATI_OFFSET(csi, 0xea4);
DUCATI_OFFSET(crops, 0x1420);
DUCATI_OFFSET(chromatix, 0x1474);
DUCATI_OFFSET(exposure, 0x1630);
_Static_assert(sizeof(struct ducati_sensor_lib) == 0x1900, "sensor library extent");
#endif
