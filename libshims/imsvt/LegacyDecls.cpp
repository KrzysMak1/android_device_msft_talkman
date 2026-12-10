/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * talkman 12L: Oreo (8.1) API used by the IMS video blob lib-imsvt.so that 12L no longer exports.
 *
 * This translation unit deliberately does NOT include the 12L headers of these classes. It
 * declares the Oreo shapes so that the compiler itself emits the exact mangled names and the
 * calling convention the blob was built against (for example graphicBuffer() returns an sp by
 * value: indirect result in x8 on arm64, AAPCS on arm). Every body only forwards to
 * LegacyImpl.cpp, which works on the real 12L classes. The fake classes have no data members and
 * no virtual functions, so these bodies never touch the object memory themselves.
 */

#include <stdint.h>

#include <utils/StrongPointer.h>

#include "LegacyImpl.h"

struct ANativeWindowBuffer;

namespace android {

class IGraphicBufferProducer;
class IGraphicBufferConsumer;
class IGraphicBufferAlloc;

// An sp<T> as the caller sees it: one pointer that owns one strong reference. Non-trivial copy
// and destructor make it returned indirectly, exactly like the real sp<T>.
struct LegacySpReturn {
    explicit LegacySpReturn(void* p) : ptr(p) {}
    LegacySpReturn(const LegacySpReturn& o) : ptr(o.ptr) {}
    ~LegacySpReturn() {}
    void* ptr;
};

class GraphicBuffer {
  public:
    GraphicBuffer(ANativeWindowBuffer* buffer, bool keepOwnership);
    int32_t lock(uint32_t usage, void** vaddr);
};

GraphicBuffer::GraphicBuffer(ANativeWindowBuffer* buffer, bool keepOwnership) {
    talkman_imsvt_gb_construct(this, buffer, keepOwnership);
}

int32_t GraphicBuffer::lock(uint32_t usage, void** vaddr) {
    return talkman_imsvt_gb_lock(this, usage, vaddr);
}

class MediaBuffer {
  public:
    explicit MediaBuffer(const sp<GraphicBuffer>& graphicBuffer);
    LegacySpReturn graphicBuffer() const;
    int refcount() const;
};

MediaBuffer::MediaBuffer(const sp<GraphicBuffer>& graphicBuffer) {
    talkman_imsvt_mb_construct(this, *reinterpret_cast<void* const*>(&graphicBuffer));
}

LegacySpReturn MediaBuffer::graphicBuffer() const {
    return LegacySpReturn(talkman_imsvt_mb_acquire_graphic_buffer(this));
}

int MediaBuffer::refcount() const {
    return talkman_imsvt_mb_refcount(this);
}

class BufferQueue {
  public:
    static void createBufferQueue(sp<IGraphicBufferProducer>* outProducer,
                                  sp<IGraphicBufferConsumer>* outConsumer,
                                  const sp<IGraphicBufferAlloc>& allocator);
};

void BufferQueue::createBufferQueue(sp<IGraphicBufferProducer>* outProducer,
                                    sp<IGraphicBufferConsumer>* outConsumer,
                                    const sp<IGraphicBufferAlloc>& /*allocator*/) {
    talkman_imsvt_create_buffer_queue(outProducer, outConsumer);
}

class Fence {
  public:
    ~Fence();
};

Fence::~Fence() {
    talkman_imsvt_fence_destroy(this);
}

}  // namespace android
