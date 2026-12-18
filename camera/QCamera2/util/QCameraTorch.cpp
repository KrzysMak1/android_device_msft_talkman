/* Copyright (c) 2026, archienz. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 *       copyright notice, this list of conditions and the following
 *       disclaimer in the documentation and/or other materials provided
 *       with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
 * BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
 * IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#define LOG_TAG "QCameraTorch"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cutils/properties.h>
#include <utils/Log.h>

#include "QCameraTorch.h"
#include "talkman_flash_logic.h"

namespace qcamera {

static const char TORCH_BRIGHTNESS[] =
        "/sys/class/leds/led:flash_torch/brightness";
static const char TORCH_MAX_BRIGHTNESS[] =
        "/sys/class/leds/led:flash_torch/max_brightness";

/* E6 (LUKA 29): Hill 3-LED flash (variant kernel TALKMAN_HILL_FLASH=1) exports the
 * torch as the LED class device "flash-torch" (hill.c, hraj9258/giannoccarol).
 * Used only when persist.vendor.camera.talkman.re16.hillflash=1 (default 0) and the
 * node exists. The kernel caps the level (hill.max_level, default 1) and refuses
 * any write while hill_stage is 0, so the value written here is only a request. */
static const char HILL_BRIGHTNESS[] = "/sys/class/leds/flash-torch/brightness";
static const char HILL_MAX_BRIGHTNESS[] = "/sys/class/leds/flash-torch/max_brightness";

static bool useHillTorch()
{
    return property_get_bool("persist.vendor.camera.talkman.re16.hillflash", 0) &&
            access(HILL_BRIGHTNESS, F_OK) == 0;
}

static int readInt(const char *path, int def)
{
    char buf[16] = {0};
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return def;
    }
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return def;
    }
    return atoi(buf);
}

bool QCameraTorch::hasTorch()
{
    if (useHillTorch())
        return access(HILL_BRIGHTNESS, W_OK) == 0 && readInt(HILL_MAX_BRIGHTNESS, 0) > 0;
    if (access(TORCH_BRIGHTNESS, W_OK) != 0) {
        ALOGV("%s: %s not writable: %s", __func__, TORCH_BRIGHTNESS,
                strerror(errno));
        return false;
    }
    return readInt(TORCH_MAX_BRIGHTNESS, 0) > 0;
}

int32_t QCameraTorch::setTorch(bool on)
{
    char buf[16];
    const bool hill = useHillTorch();
    const char *path = hill ? HILL_BRIGHTNESS : TORCH_BRIGHTNESS;
    /* Hill: brightness 1 = the lowest level that emits (hill.c maps 1..255 onto levels 1..7). */
    /* E7: level from persist.vendor.camera.talkman.re16.torchlevel (default 1 = brightness 1, as in E6);
     * the kernel still caps it (hill.max_level, default 1) */
    int level = on ? (hill ? talkman_flash::torch_brightness_for_level(
                        property_get_int32("persist.vendor.camera.talkman.re16.torchlevel", 1))
                    : readInt(TORCH_MAX_BRIGHTNESS, 255)) : 0;
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        int err = errno;
        ALOGE("%s: open %s failed: %s", __func__, path,
                strerror(err));
        return -err;
    }
    int len = snprintf(buf, sizeof(buf), "%d\n", level);
    ssize_t n = write(fd, buf, len);
    int err = (n < 0) ? errno : 0;
    close(fd);
    if (n < 0) {
        ALOGE("%s: write %s failed: %s", __func__, path,
                strerror(err));
        return -err;
    }
    ALOGI("%s: %s brightness=%d", __func__, hill ? "flash-torch (Hill)" : "led:flash_torch", level);
    return 0;
}

static const char HILL_WIN_TARGET[] = "/sys/module/msm_flash/parameters/hill_win_target";
static const char HILL_WIN_MIX[] = "/sys/module/msm_flash/parameters/hill_win_mix";

int32_t QCameraTorch::setFlashTarget(int rg, int bg)
{
    char buf[32];
    int fd = open(HILL_WIN_TARGET, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    int len = snprintf(buf, sizeof(buf), "%d %d\n", rg, bg);
    ssize_t n = write(fd, buf, len);
    int err = (n < 0) ? errno : 0;
    close(fd);
    ALOGI("%s: hill_win_target %d %d -> %s", __func__, rg, bg, err ? strerror(err) : "ok");
    return err ? -err : 0;
}

bool QCameraTorch::getFlashMix(int *rg, int *bg)
{
    char buf[32] = {0};
    int fd = open(HILL_WIN_MIX, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return n > 0 && sscanf(buf, "%d %d", rg, bg) == 2 && *rg > 0 && *bg > 0;
}

bool QCameraTorch::isTorchOn()
{
    return readInt(useHillTorch() ? HILL_BRIGHTNESS : TORCH_BRIGHTNESS, 0) > 0;
}

}; // namespace qcamera
