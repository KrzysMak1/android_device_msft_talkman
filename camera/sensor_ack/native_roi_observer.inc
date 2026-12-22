/* Included by sensor_ack.c. All state is protected by temp_guard, which
 * serializes the patched tlit0/tlcl0 imports around the kernel calls. */
#include <stdlib.h>
#include "../sensors/imx230_long_exposure/native_roi_profile.h"

static struct talkman_roi_tables roi_tables;
static struct talkman_roi_tables_ext roi_tables_ext;
static int roi_fd = -1;
static unsigned roi_slot;
static int roi_published;

static void roi_unpublish(void)
{
    if (roi_published && !unlink(TALKMAN_ROI_PROFILE_PATH))
        roi_published = 0;
}

static void roi_forget(void)
{
    roi_unpublish();
    roi_fd = -1;
    roi_slot = 0;
}

__attribute__((visibility("default")))
void talkman_sensor_roi_tables_v1(const struct talkman_roi_tables *tables)
{
    pthread_mutex_lock(&temp_guard);
    roi_forget();
    roi_tables = *tables;
    memset(&roi_tables_ext, 0, sizeof(roi_tables_ext));
    pthread_mutex_unlock(&temp_guard);
}

__attribute__((visibility("default")))
void talkman_sensor_roi_tables_ext_v1(const struct talkman_roi_tables_ext *tables)
{
    pthread_mutex_lock(&temp_guard);
    roi_forget();
    if (tables)
        roi_tables_ext = *tables;
    else
        memset(&roi_tables_ext, 0, sizeof(roi_tables_ext));
    pthread_mutex_unlock(&temp_guard);
}

static void roi_publish(void)
{
    const struct talkman_roi_profile profile = {talkman_roi_now(), getpid(), roi_slot};
    char path[] = TALKMAN_ROI_PROFILE_PATH ".XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0)
        return;
    const int written = !fchmod(fd, 0644) && write(fd, &profile, sizeof(profile)) == sizeof(profile);
    close(fd);
    if (!written || rename(path, TALKMAN_ROI_PROFILE_PATH)) {
        unlink(path);
        return;
    }
    roi_published = 1;
#ifndef SENSOR_ACK_MODEL_TEST
    __android_log_print(ANDROID_LOG_INFO, "TalkmanSensorACK",
            "TALKMAN_ROIPROFILE slot=%u gen=%llu", roi_slot,
            (unsigned long long)profile.generation);
#endif
}

/* The known mode table is the positive evidence. Other writes touching
 * stream control, scaling or output geometry revoke that evidence. */
static int roi_changes_mode(unsigned start, unsigned end)
{
    return (start <= 0x0103 && end >= 0x0100) ||
            (start <= 0x034f && end >= 0x0344) ||
            (start <= 0x040f && end >= 0x0400) ||
            (start <= 0x0902 && end >= 0x0900);
}

/* The generic sensor framework writes the output geometry right after the
 * resolution table as one word table {0x034c width, 0x034e height, 0x0342
 * line length, 0x0340 frame length}. The same size as the confirmed mode
 * keeps the confirmation; anything else still revokes it. */
static int roi_output_size_matches(const struct ack_setting *setting)
{
    if (setting->size != 4 || !roi_slot || setting->data_type != 2 ||
            setting->regs[0].address != 0x034c || setting->regs[1].address != 0x034e ||
            setting->regs[2].address != 0x0342 || setting->regs[3].address != 0x0340)
        return 0;
    const struct talkman_native_mode *mode = talkman_native_mode_by_slot(roi_slot);
    return mode && mode->width == setting->regs[0].value &&
            mode->height == setting->regs[1].value;
}

static void roi_observe(int fd, unsigned long request, const struct ack_cfg *cfg,
        int result, int rear)
{
    if (!rear) {
        if (roi_fd == fd)
            roi_forget();
        return;
    }
    if (result || request != ACK_IOCTL_TEST || !cfg) {
        roi_forget();
        return;
    }
    switch (cfg->type) {
    case 1: /* revision read */
    case 7: /* register stop table */
    case 8: /* get sensor info */
    case 9: /* get init params */
        return;
    case 2: { /* write table */
        const struct ack_setting *setting = cfg->value.setting;
        if (!setting || !setting->regs)
            break;

        const void *regs = setting->regs;
        if (regs == roi_tables.wide || regs == roi_tables.full) {
            roi_unpublish();
            roi_fd = fd;
            roi_slot = talkman_native_mode(regs == roi_tables.wide ? 11 : 12)->slot;
            return;
        }
        if ((roi_tables_ext.crop16 && regs == roi_tables_ext.crop16) ||
            (roi_tables_ext.crop17 && regs == roi_tables_ext.crop17) ||
            (roi_tables_ext.crop15 && regs == roi_tables_ext.crop15)) {
            roi_unpublish();
            roi_fd = fd;
            const unsigned dcc = regs == roi_tables_ext.crop16 ? 16 :
                    (regs == roi_tables_ext.crop17 ? 17 : 15);
            roi_slot = talkman_native_ext_mode(dcc)->slot;
            return;
        }
        if (regs == roi_tables.stop) {
            /* Clark can reuse the resolution on a stop/start of the same fd. */
            roi_unpublish();
            return;
        }
        if (regs == roi_tables.start) {
            roi_unpublish();
            if (roi_fd == fd && roi_slot)
                roi_publish();
            return;
        }
        if (roi_fd == fd && roi_output_size_matches(setting))
            return;
        for (unsigned i = 0; i < setting->size; ++i) {
            unsigned address = setting->regs[i].address;
            if (roi_changes_mode(address, address)) {
                roi_forget();
                break;
            }
        }
        return;
    }
    case 4: { /* sequential write */
        const struct ack_seq_setting *setting = (const void *)cfg->value.setting;
        if (!setting || !setting->regs)
            break;
        for (unsigned i = 0; i < setting->size; ++i) {
            const struct ack_seq_reg *reg = &setting->regs[i];
            if (reg->size && roi_changes_mode(reg->address, reg->address + reg->size - 1)) {
                roi_forget();
                break;
            }
        }
        return;
    }
    default:
        break;
    }
    roi_forget();
}
