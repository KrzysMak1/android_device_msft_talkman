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
#define LOG_TAG "android.hardware.vibrator@1.3-service.talkman"

#include <android-base/properties.h>
#include <hidl/HidlSupport.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>
#include <utils/Errors.h>
#include <utils/StrongPointer.h>

#include <memory>

#include "Vibrator.h"

using android::OK;
using android::sp;
using android::hardware::configureRpcThreadpool;
using android::hardware::joinRpcThreadpool;
using android::hardware::vibrator::V1_3::implementation::Vibrator;
using talkman::vibrator::Core;

int main() {
    const auto config = talkman::vibrator::parseConfig(
            [](const char* name) { return android::base::GetProperty(name, ""); });
    auto core = std::make_shared<Core>(std::make_shared<talkman::vibrator::SysfsIo>(),
                                       std::make_shared<talkman::vibrator::SteadyClock>(), config);
    if (!core->usable()) {
        ALOGE("qpnp-haptic timed_output not usable; not registering IVibrator");
        return 1;
    }

    sp<Vibrator> vibrator = new Vibrator(core);
    configureRpcThreadpool(1, true /* callerWillJoin */);
    // Registers 1.3 together with the interfaces it extends.
    if (vibrator->registerAsService() != OK) {
        ALOGE("Could not register android.hardware.vibrator@1.3::IVibrator");
        return 1;
    }
    joinRpcThreadpool();
    ALOGE("vibrator HIDL service exited");
    return 1;
}
