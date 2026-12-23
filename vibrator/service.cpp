/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "VibratorService"

#include <android-base/properties.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

#include <memory>
#include <string>

#include "Vibrator.h"

using aidl::android::hardware::vibrator::Vibrator;
using talkman::vibrator::Core;

int main() {
    const auto config = talkman::vibrator::parseConfig(
            [](const char* name) { return android::base::GetProperty(name, ""); });
    // Registered even if the nodes are unusable: the framework waits for a
    // declared service, and every call then returns an error.
    auto core = std::make_shared<Core>(std::make_shared<talkman::vibrator::SysfsIo>(),
                                       std::make_shared<talkman::vibrator::SteadyClock>(), config);

    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto vibrator = ndk::SharedRefBase::make<Vibrator>(core);
    const std::string name = std::string(Vibrator::descriptor) + "/default";
    if (AServiceManager_addService(vibrator->asBinder().get(), name.c_str()) != STATUS_OK) {
        ALOGE("Could not register %s", name.c_str());
        return 1;
    }
    ABinderProcess_joinThreadPool();
    return 1;
}
