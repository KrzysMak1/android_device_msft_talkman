/*
 * Copyright (C) 2020 The LineageOS Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#define LOG_TAG "TalkmanRilAudio"

#include <android-base/properties.h>
#include <android/hardware/audio/6.0/IDevicesFactory.h>
#include <dlfcn.h>
#include <log/log.h>
#include <media/AudioParameter.h>
#include <media/AudioSystem.h>

#include <mutex>

namespace android {
    extern "C" uintptr_t _ZN7android11AudioSystem16addErrorCallbackEPFviE(
            audio_error_callback cb);

    extern "C" void _ZN7android11AudioSystem16setErrorCallbackEPFviE(
            audio_error_callback cb) {
        _ZN7android11AudioSystem16addErrorCallbackEPFviE(cb);
    }
}

namespace android {
namespace {

using hardware::audio::V6_0::IDevicesFactory;
using hardware::audio::V6_0::IPrimaryDevice;
using hardware::audio::V6_0::ParameterValue;
using hardware::audio::V6_0::Result;
using hardware::hidl_string;
using hardware::hidl_vec;

constexpr char kAudioHalProperty[] = "persist.vendor.talkman.ril.audio_hal";
std::mutex gPrimaryMutex;
sp<IPrimaryDevice> gPrimary;

bool useAudioHal() {
    static const bool enabled = base::GetBoolProperty(kAudioHalProperty, false);
    return enabled;
}

sp<IPrimaryDevice> getPrimary() {
    std::lock_guard<std::mutex> lock(gPrimaryMutex);
    if (gPrimary != nullptr) {
        return gPrimary;
    }

    // qcril calls this from its event thread. Do not wait for service registration.
    const auto factory = IDevicesFactory::tryGetService();
    if (factory == nullptr) {
        ALOGW("Primary Audio HAL factory unavailable");
        return nullptr;
    }
    const auto opened = factory->openPrimaryDevice(
            [](Result result, const sp<IPrimaryDevice>& device) {
                if (result == Result::OK) {
                    gPrimary = device;
                }
            });
    if (!opened.isOk() || gPrimary == nullptr) {
        ALOGW("Cannot open primary Audio HAL");
        gPrimary.clear();
    } else {
        ALOGI("Using primary Audio HAL for legacy RIL parameters");
    }
    return gPrimary;
}

void invalidatePrimary(const sp<IPrimaryDevice>& device) {
    std::lock_guard<std::mutex> lock(gPrimaryMutex);
    if (gPrimary == device) {
        gPrimary.clear();
    }
}

}  // namespace

String8 AudioSystem::getParameters(audio_io_handle_t io, const String8& keys) {
    if (!useAudioHal()) {
        using GetParameters = String8 (*)(audio_io_handle_t, const String8&);
        static const auto original = reinterpret_cast<GetParameters>(
                dlsym(RTLD_NEXT, "_ZN7android11AudioSystem13getParametersEiRKNS_7String8E"));
        return original != nullptr ? original(io, keys) : String8();
    }
    if (io != AUDIO_IO_HANDLE_NONE) {
        return {};
    }
    const auto device = getPrimary();
    if (device == nullptr) {
        return {};
    }

    const AudioParameter query(keys);
    hidl_vec<hidl_string> halKeys;
    halKeys.resize(query.size());
    for (size_t i = 0; i < query.size(); ++i) {
        String8 key;
        query.getAt(i, key);
        halKeys[i] = key.c_str();
    }

    AudioParameter reply;
    const auto status = device->getParameters({}, halKeys,
            [&reply](Result result, const hidl_vec<ParameterValue>& values) {
                if (result == Result::OK) {
                    for (const auto& value : values) {
                        reply.add(String8(value.key.c_str()), String8(value.value.c_str()));
                    }
                }
            });
    if (!status.isOk()) {
        ALOGW("Primary Audio HAL getParameters transaction failed");
        invalidatePrimary(device);
        return {};
    }
    return reply.toString();
}

status_t AudioSystem::setParameters(audio_io_handle_t io, const String8& keyValues) {
    if (!useAudioHal()) {
        using SetParameters = status_t (*)(audio_io_handle_t, const String8&);
        static const auto original = reinterpret_cast<SetParameters>(
                dlsym(RTLD_NEXT, "_ZN7android11AudioSystem13setParametersEiRKNS_7String8E"));
        return original != nullptr ? original(io, keyValues) : NO_INIT;
    }
    if (io != AUDIO_IO_HANDLE_NONE) {
        return BAD_VALUE;
    }
    const auto device = getPrimary();
    if (device == nullptr) {
        return NO_INIT;
    }

    const AudioParameter request(keyValues);
    hidl_vec<ParameterValue> values;
    values.resize(request.size());
    for (size_t i = 0; i < request.size(); ++i) {
        String8 key, value;
        request.getAt(i, key, value);
        values[i].key = key.c_str();
        values[i].value = value.c_str();
    }

    const auto status = device->setParameters({}, values);
    if (!status.isOk()) {
        ALOGW("Primary Audio HAL setParameters transaction failed");
        invalidatePrimary(device);
        return DEAD_OBJECT;
    }
    if (status != Result::OK) {
        ALOGW("Primary Audio HAL rejected setParameters: %d", static_cast<int>(Result(status)));
        return INVALID_OPERATION;
    }
    return OK;
}

}  // namespace android
