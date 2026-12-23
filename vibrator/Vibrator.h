/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/vibrator/BnVibrator.h>

#include <memory>
#include <vector>

#include "VibratorCore.h"

namespace aidl {
namespace android {
namespace hardware {
namespace vibrator {

// Thin AIDL (version 2) face of talkman::vibrator::Core.
//
// No CAP_COMPOSE_EFFECTS: composition promises primitives that are a few
// milliseconds long, scaled and precisely spaced, and an ERM motor needs tens
// of milliseconds to start and stop. No PWLE, frequency or always-on either.
class Vibrator : public BnVibrator {
  public:
    explicit Vibrator(std::shared_ptr<talkman::vibrator::Core> core) : mCore(std::move(core)) {}

    ndk::ScopedAStatus getCapabilities(int32_t* capabilities) override;
    ndk::ScopedAStatus off() override;
    ndk::ScopedAStatus on(int32_t timeoutMs,
                          const std::shared_ptr<IVibratorCallback>& callback) override;
    ndk::ScopedAStatus perform(Effect effect, EffectStrength strength,
                               const std::shared_ptr<IVibratorCallback>& callback,
                               int32_t* lengthMs) override;
    ndk::ScopedAStatus getSupportedEffects(std::vector<Effect>* effects) override;
    ndk::ScopedAStatus setAmplitude(float amplitude) override;
    ndk::ScopedAStatus setExternalControl(bool enabled) override;
    ndk::ScopedAStatus getCompositionDelayMax(int32_t* delayMs) override;
    ndk::ScopedAStatus getCompositionSizeMax(int32_t* size) override;
    ndk::ScopedAStatus getSupportedPrimitives(std::vector<CompositePrimitive>* primitives) override;
    ndk::ScopedAStatus getPrimitiveDuration(CompositePrimitive primitive,
                                            int32_t* durationMs) override;
    ndk::ScopedAStatus compose(const std::vector<CompositeEffect>& composite,
                               const std::shared_ptr<IVibratorCallback>& callback) override;
    ndk::ScopedAStatus getSupportedAlwaysOnEffects(std::vector<Effect>* effects) override;
    ndk::ScopedAStatus alwaysOnEnable(int32_t id, Effect effect, EffectStrength strength) override;
    ndk::ScopedAStatus alwaysOnDisable(int32_t id) override;
    ndk::ScopedAStatus getResonantFrequency(float* frequencyHz) override;
    ndk::ScopedAStatus getQFactor(float* qFactor) override;
    ndk::ScopedAStatus getFrequencyResolution(float* resolutionHz) override;
    ndk::ScopedAStatus getFrequencyMinimum(float* minimumHz) override;
    ndk::ScopedAStatus getBandwidthAmplitudeMap(std::vector<float>* map) override;
    ndk::ScopedAStatus getPwlePrimitiveDurationMax(int32_t* durationMs) override;
    ndk::ScopedAStatus getPwleCompositionSizeMax(int32_t* size) override;
    ndk::ScopedAStatus getSupportedBraking(std::vector<Braking>* braking) override;
    ndk::ScopedAStatus composePwle(const std::vector<PrimitivePwle>& composite,
                                   const std::shared_ptr<IVibratorCallback>& callback) override;

  private:
    const std::shared_ptr<talkman::vibrator::Core> mCore;
};

}  // namespace vibrator
}  // namespace hardware
}  // namespace android
}  // namespace aidl
