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

LOCAL_PATH := $(call my-dir)

# Camera (QCamera2) and GNSS HIDL are rebuilt in-tree — no camera/gps .so shims.
# Real shims are Soong:
#   libcutils/Android.bp (strdup16to8 / strdup8to16) for ATFWD/cnd/libcne
#   libaudioclient/Android.bp (AudioSystem::setErrorCallback) for the RIL blob
#   /vendor/lib64/libril-qc-qmi-1.so — measured: rild dlopen fails without it.
#   libsensor/Android.bp (SensorManager::createEventQueue) for slim_daemon.
