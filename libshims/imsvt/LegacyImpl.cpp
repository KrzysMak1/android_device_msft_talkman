/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * talkman 12L: implementation of the Oreo API for lib-imsvt.so on the real 12L classes.
 *
 * lib-imsvt.so (VideoReceiver::ConfigureDecoder / EnablePort) does, per decoder output buffer:
 *     gb = new GraphicBuffer(anb, false);      // anb dequeued from the display ANativeWindow
 *     mb = new MediaBuffer(gb);
 * and later uses only mb->graphicBuffer(), mb->refcount(), mb->setObserver(), the virtual
 * mb->release() (vtable slot 0 in Oreo and 12L), gb->lock()/unlock()/getNativeBuffer() and
 * RefBase reference counting (RefBase is the primary base at offset 0 in both).
 *
 * The blob allocates both objects itself; ims/patch_video_blobs.py raises those allocations to
 * 256/160 (GraphicBuffer, arm64/arm) and 128/64 (MediaBuffer), checked here at build time and
 * against the real heap block at run time.
 *
 * Oreo GraphicBuffer(ANativeWindowBuffer*, bool) kept a reference to the wrapped buffer
 * (mWrappedBuffer). 12L ~GraphicBuffer is private, so no subclass can carry it; the reference is
 * parked here until the MediaBuffer built from that GraphicBuffer takes it over, and that
 * MediaBuffer (a subclass, ~MediaBuffer is protected) releases it together with its
 * sp<GraphicBuffer>. Nothing is kept in a global table after that.
 */

#include <malloc.h>
#include <unistd.h>

#include <mutex>
#include <new>
#include <unordered_map>

#include <gui/BufferQueue.h>
#include <log/log.h>
#include <media/stagefright/MediaBuffer.h>
#include <ui/Fence.h>
#include <ui/GraphicBuffer.h>

#include "LegacyImpl.h"

using namespace android;

namespace {

#if defined(__LP64__)
constexpr size_t kGraphicBufferBlock = 256;  // patch_video_blobs.py: 232 -> 256
constexpr size_t kMediaBufferBlock = 128;    // patch_video_blobs.py: 104 -> 128
#else
constexpr size_t kGraphicBufferBlock = 160;  // 136 -> 160
constexpr size_t kMediaBufferBlock = 64;     // 52 -> 64
#endif

class LegacyMediaBuffer : public MediaBuffer {
  public:
    LegacyMediaBuffer(const sp<GraphicBuffer>& gb, sp<ANativeWindowBuffer> wrapped)
        // Oreo MediaBuffer(const sp<GraphicBuffer>&): no data, size 1, range [0, 1).
        : MediaBuffer(nullptr, 1), mGraphicBuffer(gb), mWrapped(std::move(wrapped)) {}

    // Overridden so that this file never emits the 12L inline MediaBuffer::refcount(): that
    // mangled name is exported by LegacyDecls.cpp as the Oreo non-virtual refcount(), and a
    // second, hidden inline copy would make the linker hide the merged symbol.
    int refcount() const override {
        return MediaBuffer::localRefcount() + MediaBuffer::remoteRefcount();
    }

    sp<GraphicBuffer> mGraphicBuffer;

  protected:
    ~LegacyMediaBuffer() override = default;

  private:
    sp<ANativeWindowBuffer> mWrapped;
};

static_assert(sizeof(GraphicBuffer) <= kGraphicBufferBlock,
              "12L GraphicBuffer no longer fits the patched lib-imsvt allocation");
static_assert(sizeof(LegacyMediaBuffer) <= kMediaBufferBlock,
              "LegacyMediaBuffer no longer fits the patched lib-imsvt allocation");

std::mutex gLock;
// GraphicBuffer built by the legacy constructor -> the buffer it wraps, until its MediaBuffer.
std::unordered_map<const void*, sp<ANativeWindowBuffer>> gWrapped;

void checkBlock(const void* self, size_t need, const char* what) {
    const size_t usable = malloc_usable_size(const_cast<void*>(self));
    if (usable < need) {
        LOG_ALWAYS_FATAL("talkman imsvt shim: %s block %zu < %zu (unpatched lib-imsvt?)", what,
                         usable, need);
    }
}

}  // namespace

extern "C" void talkman_imsvt_gb_construct(void* self, ANativeWindowBuffer* buffer,
                                           bool keepOwnership) {
    checkBlock(self, sizeof(GraphicBuffer), "GraphicBuffer");
    LOG_ALWAYS_FATAL_IF(buffer == nullptr, "talkman imsvt shim: GraphicBuffer(nullptr)");
    new (self) GraphicBuffer(buffer->handle,
                             keepOwnership ? GraphicBuffer::TAKE_HANDLE : GraphicBuffer::WRAP_HANDLE,
                             static_cast<uint32_t>(buffer->width),
                             static_cast<uint32_t>(buffer->height), buffer->format,
                             static_cast<uint32_t>(buffer->layerCount), buffer->usage,
                             static_cast<uint32_t>(buffer->stride));
    std::lock_guard<std::mutex> lock(gLock);
    gWrapped[self] = buffer;
}

extern "C" int32_t talkman_imsvt_gb_lock(void* self, uint32_t usage, void** vaddr) {
    return static_cast<GraphicBuffer*>(self)->lock(usage, vaddr);
}

extern "C" void talkman_imsvt_mb_construct(void* self, void* graphicBuffer) {
    checkBlock(self, sizeof(LegacyMediaBuffer), "MediaBuffer");
    sp<GraphicBuffer> gb = static_cast<GraphicBuffer*>(graphicBuffer);
    sp<ANativeWindowBuffer> wrapped;
    {
        std::lock_guard<std::mutex> lock(gLock);
        auto it = gWrapped.find(graphicBuffer);
        if (it != gWrapped.end()) {
            wrapped = std::move(it->second);
            gWrapped.erase(it);
        }
    }
    new (self) LegacyMediaBuffer(gb, std::move(wrapped));
}

extern "C" void* talkman_imsvt_mb_acquire_graphic_buffer(const void* self) {
    // Only MediaBuffers built by talkman_imsvt_mb_construct reach here: graphicBuffer() is not a
    // 12L symbol, so nothing else can call it.
    const auto* mb = static_cast<const LegacyMediaBuffer*>(static_cast<const MediaBuffer*>(self));
    GraphicBuffer* gb = mb->mGraphicBuffer.get();
    if (gb != nullptr) gb->incStrong(self);  // the caller's sp now owns this reference
    return gb;
}

extern "C" int talkman_imsvt_mb_refcount(const void* self) {
    // Non-virtual on purpose: MediaBuffer::refcount() is the symbol this module exports.
    const auto* mb = static_cast<const MediaBuffer*>(self);
    return mb->MediaBuffer::localRefcount() + mb->MediaBuffer::remoteRefcount();
}

extern "C" void talkman_imsvt_create_buffer_queue(void* outProducer, void* outConsumer) {
    BufferQueue::createBufferQueue(static_cast<sp<IGraphicBufferProducer>*>(outProducer),
                                   static_cast<sp<IGraphicBufferConsumer>*>(outConsumer),
                                   /*consumerIsSurfaceFlinger=*/false);
}

extern "C" void talkman_imsvt_fence_destroy(void* self) {
    // 12L ~Fence() is the defaulted destructor of its only member, base::unique_fd mFenceFd.
    const int fd = static_cast<const Fence*>(self)->get();
    if (fd >= 0) ::close(fd);
}
