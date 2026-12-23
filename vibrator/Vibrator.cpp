/*
 * Copyright (C) 2016 The Android Open Source Project
 * Copyright (C) 2018 The LineageOS Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#define LOG_TAG "VibratorService"

#include "Vibrator.h"

namespace android {
namespace hardware {
namespace vibrator {
namespace V1_3 {
namespace implementation {

using talkman::vibrator::Result;

static Status toStatus(Result result) {
    switch (result) {
        case Result::OK:
            return Status::OK;
        case Result::UNSUPPORTED:
            return Status::UNSUPPORTED_OPERATION;
        case Result::BAD_VALUE:
            return Status::BAD_VALUE;
        default:
            return Status::UNKNOWN_ERROR;
    }
}

Return<Status> Vibrator::on(uint32_t timeoutMs) {
    return toStatus(mCore->on(timeoutMs));
}

Return<Status> Vibrator::off() {
    return toStatus(mCore->off());
}

Return<bool> Vibrator::supportsAmplitudeControl() {
    return mCore->hasAmplitude();
}

Return<Status> Vibrator::setAmplitude(uint8_t amplitude) {
    return toStatus(mCore->setAmplitude(amplitude));
}

Return<void> Vibrator::performUpTo(int32_t effect, int32_t limit, EffectStrength strength,
                                   const perform_cb& _hidl_cb) {
    uint32_t lengthMs = 0;
    Result result = Result::UNSUPPORTED;
    if (effect >= 0 && effect <= limit) {
        result = mCore->perform(effect, static_cast<int32_t>(strength), &lengthMs);
    }
    _hidl_cb(toStatus(result), lengthMs);
    return Void();
}

Return<void> Vibrator::perform(V1_0::Effect effect, EffectStrength strength, perform_cb _hidl_cb) {
    return performUpTo(static_cast<int32_t>(effect),
                       static_cast<int32_t>(V1_0::Effect::DOUBLE_CLICK), strength, _hidl_cb);
}

Return<void> Vibrator::perform_1_1(V1_1::Effect_1_1 effect, EffectStrength strength,
                                   perform_1_1_cb _hidl_cb) {
    return performUpTo(static_cast<int32_t>(effect),
                       static_cast<int32_t>(V1_1::Effect_1_1::TICK), strength, _hidl_cb);
}

Return<void> Vibrator::perform_1_2(V1_2::Effect effect, EffectStrength strength,
                                   perform_1_2_cb _hidl_cb) {
    return performUpTo(static_cast<int32_t>(effect),
                       static_cast<int32_t>(V1_2::Effect::RINGTONE_15), strength, _hidl_cb);
}

Return<bool> Vibrator::supportsExternalControl() {
    return false;
}

Return<Status> Vibrator::setExternalControl(bool) {
    return Status::UNSUPPORTED_OPERATION;
}

Return<void> Vibrator::perform_1_3(Effect effect, EffectStrength strength,
                                   perform_1_3_cb _hidl_cb) {
    return performUpTo(static_cast<int32_t>(effect), static_cast<int32_t>(Effect::TEXTURE_TICK),
                       strength, _hidl_cb);
}

}  // namespace implementation
}  // namespace V1_3
}  // namespace vibrator
}  // namespace hardware
}  // namespace android
