#
# Copyright 2016 The Android Open Source Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_CFLAGS := -Wno-unused-parameter
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_PROPRIETARY_MODULE := true
LOCAL_SRC_FILES := thermal.c
LOCAL_HEADER_LIBRARIES := libhardware_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE := thermal.talkman
include $(BUILD_SHARED_LIBRARY)

# NOT 1:1 with Windows. A declared but disabled service must not block boot.
ifeq ($(TARGET_DEVICE),talkman)
ifeq ($(shell grep -c TALKMAN_THERMAL_OPTIONAL frameworks/base/services/core/java/com/android/server/power/ThermalManagerService.java),0)
$(error Apply device/msft/talkman/patches/frameworks/base/0008 before building the optional thermal HAL)
endif
endif

include $(CLEAR_VARS)
LOCAL_MODULE := android.hardware.thermal@2.0-service.talkman
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := Sensors.cpp service.cpp
LOCAL_CPP_STD := c++17
LOCAL_SHARED_LIBRARIES := libhidlbase libutils android.hardware.thermal@1.0 android.hardware.thermal@2.0
LOCAL_INIT_RC := thermal.rc
LOCAL_VINTF_FRAGMENTS := thermal.xml
include $(BUILD_EXECUTABLE)

# NOT 1:1 with Windows. Opt-in thermal-engine config selector with strict
# validation and fallback to /vendor/etc/thermal-engine-talkman.conf.
include $(CLEAR_VARS)
LOCAL_MODULE := thermal-engine-wrapper
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := BoardGuard.cpp ThermalConfig.cpp thermal_wrapper.cpp
LOCAL_CPP_STD := c++17
LOCAL_SHARED_LIBRARIES := liblog
include $(BUILD_EXECUTABLE)
