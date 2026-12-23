/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "VibratorService"

#include "Vibrator.h"

#include <log/log.h>

#include <algorithm>
#include <cmath>

namespace aidl {
namespace android {
namespace hardware {
namespace vibrator {

using talkman::vibrator::Core;
using talkman::vibrator::Result;

namespace {

ndk::ScopedAStatus unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus toStatus(Result result) {
    switch (result) {
        case Result::OK:
            return ndk::ScopedAStatus::ok();
        case Result::UNSUPPORTED:
            return unsupported();
        case Result::BAD_VALUE:
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        default:
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
}

Core::Callback completion(const std::shared_ptr<IVibratorCallback>& callback) {
    if (callback == nullptr) return nullptr;
    return [callback] {
        if (!callback->onComplete().isOk()) ALOGE("onComplete failed");
    };
}

}  // namespace

ndk::ScopedAStatus Vibrator::getCapabilities(int32_t* capabilities) {
    *capabilities = IVibrator::CAP_ON_CALLBACK | IVibrator::CAP_PERFORM_CALLBACK;
    if (mCore->hasAmplitude()) *capabilities |= IVibrator::CAP_AMPLITUDE_CONTROL;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::off() {
    return toStatus(mCore->off());
}

ndk::ScopedAStatus Vibrator::on(int32_t timeoutMs,
                                const std::shared_ptr<IVibratorCallback>& callback) {
    if (timeoutMs < 0) return toStatus(Result::BAD_VALUE);
    return toStatus(mCore->on(timeoutMs, completion(callback)));
}

ndk::ScopedAStatus Vibrator::perform(Effect effect, EffectStrength strength,
                                     const std::shared_ptr<IVibratorCallback>& callback,
                                     int32_t* lengthMs) {
    uint32_t total = 0;
    const Result result =
            mCore->perform(static_cast<int32_t>(effect), static_cast<int32_t>(strength), &total,
                           completion(callback));
    *lengthMs = static_cast<int32_t>(total);
    return toStatus(result);
}

ndk::ScopedAStatus Vibrator::getSupportedEffects(std::vector<Effect>* effects) {
    effects->clear();
    for (auto effect : mCore->supportedEffects()) {
        effects->push_back(static_cast<Effect>(effect));
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setAmplitude(float amplitude) {
    if (!mCore->hasAmplitude()) return unsupported();
    // Written this way so that NaN is rejected as well.
    if (!(amplitude > 0.0f && amplitude <= 1.0f)) return toStatus(Result::BAD_VALUE);
    const int level = std::max(1, static_cast<int>(std::lround(amplitude * 255.0f)));
    return toStatus(mCore->setAmplitude(level));
}

ndk::ScopedAStatus Vibrator::setExternalControl(bool) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getCompositionDelayMax(int32_t*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getCompositionSizeMax(int32_t*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getSupportedPrimitives(std::vector<CompositePrimitive>*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getPrimitiveDuration(CompositePrimitive, int32_t*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::compose(const std::vector<CompositeEffect>&,
                                     const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getSupportedAlwaysOnEffects(std::vector<Effect>*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::alwaysOnEnable(int32_t, Effect, EffectStrength) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::alwaysOnDisable(int32_t) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getResonantFrequency(float*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getQFactor(float*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getFrequencyResolution(float*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getFrequencyMinimum(float*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getBandwidthAmplitudeMap(std::vector<float>*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getPwlePrimitiveDurationMax(int32_t*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getPwleCompositionSizeMax(int32_t*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::getSupportedBraking(std::vector<Braking>*) {
    return unsupported();
}
ndk::ScopedAStatus Vibrator::composePwle(const std::vector<PrimitivePwle>&,
                                         const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

}  // namespace vibrator
}  // namespace hardware
}  // namespace android
}  // namespace aidl
