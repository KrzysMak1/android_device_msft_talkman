# Copyright 2010 The Android Open Source Project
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

LOCAL_PATH:= $(call my-dir)

# AudioSystem stubs for libril-qc-qmi-1.so (patched to need this library)
include $(CLEAR_VARS)
LOCAL_SRC_FILES := audiosystem_vendor_shim.cpp
LOCAL_MODULE := libaudioclient_shim_vendor
LOCAL_SHARED_LIBRARIES := libutils
LOCAL_VENDOR_MODULE := true
include $(BUILD_SHARED_LIBRARY)

# Slim_shim
include $(CLEAR_VARS)
LOCAL_SRC_FILES := slim_shim.cpp
LOCAL_MODULE := slim_shim
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := true
LOCAL_VENDOR_MODULE := true
LOCAL_CFLAGS_arm64 := -DLIBSHIMS_64BIT
include $(BUILD_SHARED_LIBRARY)

# SensorManager without sensors for liboemcamera / imglib (patched to need it)
include $(CLEAR_VARS)
LOCAL_SRC_FILES := sensor_camera_stub.cpp
LOCAL_MODULE := libsensor_camera_stub
LOCAL_SHARED_LIBRARIES := libutils
LOCAL_VENDOR_MODULE := true
LOCAL_32_BIT_ONLY := true
LOCAL_CFLAGS := -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libcamera_delayfree
LOCAL_SRC_FILES := camera_delayfree.c
LOCAL_SHARED_LIBRARIES := libdl
LOCAL_CFLAGS := -Wall -Werror
LOCAL_VENDOR_MODULE := true
LOCAL_32_BIT_ONLY := true
include $(BUILD_SHARED_LIBRARY)

# Stand-ins for the cityman RIL libraries (cityman_ril_stub.c). A kernel tree
# that carries tools/cityman-ril provides modules with these names itself.
ifeq ($(wildcard kernel/mmo/msm8994/tools/cityman-ril/Android.mk),)
$(foreach lib,libcityman_ds_target libcityman_ril_init,\
    $(eval include $(CLEAR_VARS))\
    $(eval LOCAL_SRC_FILES := cityman_ril_stub.c)\
    $(eval LOCAL_MODULE := $(lib))\
    $(eval LOCAL_VENDOR_MODULE := true)\
    $(eval include $(BUILD_SHARED_LIBRARY)))
endif
