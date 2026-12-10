// SPDX-License-Identifier: Apache-2.0
// Bridge between LegacyDecls.cpp (Oreo shapes) and LegacyImpl.cpp (real 12L classes).
#pragma once
#include <stdint.h>

struct ANativeWindowBuffer;

extern "C" {
void talkman_imsvt_gb_construct(void* self, ANativeWindowBuffer* buffer, bool keepOwnership);
int32_t talkman_imsvt_gb_lock(void* self, uint32_t usage, void** vaddr);
void talkman_imsvt_mb_construct(void* self, void* graphicBuffer);
void* talkman_imsvt_mb_acquire_graphic_buffer(const void* self);
int talkman_imsvt_mb_refcount(const void* self);
void talkman_imsvt_create_buffer_queue(void* outProducer, void* outConsumer);
void talkman_imsvt_fence_destroy(void* self);
}
