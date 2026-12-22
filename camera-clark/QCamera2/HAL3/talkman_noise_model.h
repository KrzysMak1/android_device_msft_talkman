#ifndef TALKMAN_NOISE_MODEL_H
#define TALKMAN_NOISE_MODEL_H
#include <stddef.h>
#include "talkman_dng_profile.h"
#include "../../windows_lsc/front_owner_identity.h"

/* The DCC is the stock Windows file (fixed hash); the NVM is this phone's
 * own parsed NVM and must be structurally valid (windows_lsc/talkman_nvm_check.h).
 * Provision the NVM from the phone in use.
 */
static inline int talkman_owner_noise_profile(bool front)
{
    if (!front) {
        return talkman_rear_calibration_matches("/vendor/etc/camera/windows-rear.dcc",
                "/data/vendor/camera/windows-owner-parsed-nvm.bin") ? 0 : -1;
    }
    if (!talkman_dng_file_fingerprint("/vendor/etc/camera/windows-front.dcc",
                                     FRONT_DCC_SIZE, FRONT_DCC_FNV) ||
        !talkman_nvm_file_valid("/data/vendor/camera/windows-owner-front-parsed-nvm.bin", 1))
        return -1;
    return 1;
}
/* DNG/Android NoiseProfile for this RM-1104 (18 Nov 2026): photon-transfer
 * measurement of real RAW16 (per-pixel temporal variance of 16 frames per
 * stage, binned by mean, normalized to white-black). The daemon capability
 * reported S only for the rear (about 2.8x high) and O=0, and all zeros for
 * the front, which is not a valid DNG noise model.
 *   S(ISO) = s * ISO                  (shot noise, linear in total gain)
 *   O(ISO) = b * ISO^2 + c            (read noise after gain + post-gain floor)
 * Rear fit: S/ISO 3.45..3.77e-6 over ISO100..3200, dark variance within 3%.
 * Front fit: S/ISO 3.74..4.32e-6 over ISO50..800, dark variance within 15%.
 * Measured on one unit (RM-1104, 18 Nov 2026) and used as the default for
 * every unit: noise of the same sensor/ISP differs only slightly between
 * units; a per-unit measurement is not computed from the NVM.  Not a
 * Windows-original calibration. Returns 0 on
 * success, non-zero for an unknown camera or invalid sensitivity. */
static inline int talkman_noise_model(unsigned camera, int sensitivity, double *s, double *o)
{
    static const double s_per_iso[2] = {3.6119e-06, 3.9580e-06};
    static const double o_iso2[2] = {4.5829e-11, 2.1580e-11};
    static const double o_const[2] = {6.0815e-07, 1.1337e-07};
    if (camera > 1 || sensitivity <= 0 || !s || !o)
        return 1;
    const double iso = (double)sensitivity;
    *s = s_per_iso[camera] * iso;
    *o = o_iso2[camera] * iso * iso + o_const[camera];
    return 0;
}
#endif
