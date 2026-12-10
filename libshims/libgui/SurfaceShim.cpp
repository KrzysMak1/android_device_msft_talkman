/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * talkman 12L: Oreo IMS video blobs (lib-imsvt.so, libimsmedia_jni.so from the Nexus 5X
 * 8.1 vendor image) construct a Surface with the two-argument constructor
 *   android::Surface::Surface(const sp<IGraphicBufferProducer>&, bool)
 * 12L only exports the three-argument one (extra surfaceControlHandle, default nullptr).
 *
 * The blobs allocate the object themselves (operator new) with the Oreo sizeof(Surface)
 * and then call this constructor on that memory. Measured in the blobs' disassembly:
 *   64-bit: lib-imsvt 3480 bytes, libimsmedia_jni 3640 bytes;  32-bit: lib-imsvt 1776 bytes.
 * Those are too small for 12L (8168 / 6192), so ims/patch_video_blobs.py raises all of them to
 * 8192 and the build installs the patched blobs. Constructing in place is only safe if it fits:
 *   - static_assert: the 12L Surface must fit the smallest measured allocation;
 *   - at run time the actual heap block size is checked; a too-small block aborts with a
 *     clear message instead of corrupting the heap.
 */

#include <malloc.h>
#include <new>

#include <gui/IGraphicBufferProducer.h>
#include <gui/Surface.h>
#include <log/log.h>

namespace {
// ims/patch_video_blobs.py raises every blob allocation to 8192 bytes (12L: 8168 arm64, 6192 arm).
constexpr size_t kSmallestBlobAllocation = 8192;
static_assert(sizeof(android::Surface) <= kSmallestBlobAllocation,
              "12L android::Surface is larger than the Oreo blobs allocate");
}  // namespace

extern "C" void _ZN7android7SurfaceC1ERKNS_2spINS_22IGraphicBufferProducerEEEb(
        void* self, const android::sp<android::IGraphicBufferProducer>& producer,
        bool controlledByApp) {
    const size_t usable = malloc_usable_size(self);
    if (usable < sizeof(android::Surface)) {
        LOG_ALWAYS_FATAL("talkman Surface shim: caller block %zu < sizeof(Surface) %zu",
                         usable, sizeof(android::Surface));
    }
    new (self) android::Surface(producer, controlledByApp);
}
