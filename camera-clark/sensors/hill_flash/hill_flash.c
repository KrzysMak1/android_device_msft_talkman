/* SPDX-License-Identifier: Apache-2.0 */
/*
 * libflash_hill.so for the Talkman variant (E6, LUKA 29).
 *
 * Written from scratch in this port.  The ABI of Clark's flash library was
 * measured in this ROM's libmmcamera_mot_imx230_clark.so (static asserts
 * below).  The register values are facts of the part, published GPL-2.0 device tree data of
 * Himanshu Raj (hraj9258, github.com/hraj9258/android_kernel_mmo_msm8994,
 * talkman-cam-clean, bb9466cbe5d10c71171ac884356499c0c7cebf81,
 * msm8992-talkman-camera.dtsi) and Windows qccamflash8992.sys (0x409a00 ...).
 * hraj9258's userspace library flash_lib_hill.c is NOT copied: its repository
 * states no license.
 *
 * The variant kernel (msm_flash_hill.c, hill_dt_only=1, the default) ignores
 * every table below and uses the device tree sequences of the variant DTB.
 * The tables are therefore only used if someone sets hill_dt_only=0, and they
 * are deliberately SAFE for that case: lowest levels, no 08=06 in INIT.
 *   - NOT the Windows INIT bytes (02..04=C0 05=19 08=06): they would switch the
 *     LEDs on at level 6 as soon as the table is written.
 *   - LOW = level 1, HIGH = level 2 (bits [7:5] of 02..04), torch enable 06.
 * NOT 1:1 with Windows (see changes.md, "Hill flash").
 */
#include <stddef.h>
#include <stdint.h>

enum { HILL_I2C = 1, BYTE_ADDRESS = 1, BYTE_DATA = 1 };
enum { SETTINGS_CAPACITY = 12, SOURCE_COUNT = 3 };

struct flash_register {
    uint16_t address, value;
    uint32_t delay;
};

struct flash_setting {
    struct flash_register regs[SETTINGS_CAPACITY];
    uint16_t count, reserved;
    uint32_t address_type, data_type;
    uint16_t delay, tail;
};

struct flash_library {
    /* The kernel owns CCI power and the GPIO. Empty power arrays are intentional. */
    uint8_t reserved[0x24];
    uint32_t driver_type;
    uint32_t power[0x550 / sizeof(uint32_t)];
    uint32_t slave_address;
    uint32_t reserved_after_address[2];
    struct flash_setting init, off, low, high;
    uint32_t reserved_after_tables;
    int32_t current[SOURCE_COUNT], reserved_current[SOURCE_COUNT];
    uint32_t duration[SOURCE_COUNT];
};

#define AT(type, field, offset) _Static_assert(offsetof(struct type, field) == (offset), #field)
AT(flash_library, driver_type, 0x24);
AT(flash_library, power, 0x28);
AT(flash_library, slave_address, 0x578);
AT(flash_library, init, 0x584);
AT(flash_library, off, 0x5f4);
AT(flash_library, low, 0x664);
AT(flash_library, high, 0x6d4);
AT(flash_library, current, 0x748);
AT(flash_library, duration, 0x760);
AT(flash_setting, count, 0x60);
AT(flash_setting, address_type, 0x64);
AT(flash_setting, data_type, 0x68);
AT(flash_setting, delay, 0x6c);
AT(flash_register, address, 0);
AT(flash_register, value, 2);
AT(flash_register, delay, 4);
_Static_assert(sizeof(struct flash_register) == 8, "entry size");
_Static_assert(sizeof(struct flash_setting) == 0x70, "table size");
_Static_assert(sizeof(struct flash_library) == 0x76c, "library size");

#define REG(a, v) { .address = a, .value = v }
#define SETTING(n, ...) { .regs = { __VA_ARGS__ }, .count = n, \
                         .address_type = BYTE_ADDRESS, .data_type = BYTE_DATA }
#define LEVEL(n) SETTING(7, REG(2, (n) << 5), REG(3, (n) << 5), REG(4, (n) << 5), \
                         REG(5, 0x19), REG(6, 0), REG(7, 0), REG(8, 6))

static struct flash_library hill = {
    .driver_type = HILL_I2C,
    .slave_address = 0x60,
    .init = SETTING(1, REG(5, 0x00)),                /* mode: power on (hraj9258 DT) */
    .off = SETTING(2, REG(8, 0x03), REG(5, 0x04)),   /* standby, then power off (also Windows) */
    .low = LEVEL(1),
    .high = LEVEL(2),
    /* Clark's single-source ioctl metadata, kept from the Sky library; the
     * kernel does not derive a Hill current from it. */
    .current = {1500, 0, 0},
    .duration = {40, 0, 0},
};

__attribute__((visibility("default"))) void *flash_driver_open_lib(void)
{
    return &hill;
}
