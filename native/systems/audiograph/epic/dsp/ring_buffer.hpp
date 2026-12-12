// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Dsp.h
//           Engine/Source/Runtime/SignalProcessing/Public/DSP/AlignedBuffer.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - TCircularAudioBuffer<float> -> RingBuffer; its TArray is a Rel<float> carved
//    from the op state, so capacity is fixed at init (no Reserve).
//  - FThreadSafeCounter -> plain counters: only the audio thread uses it.
//  - FAlignedFloatBuffer (AlignedBuffer.h) -> Rel<float> with 16-byte alignment,
//    here and in every other ported class.
//  - push and peek copy in runs instead of sample by sample (same samples).
#ifndef AGES_AG_EPIC_DSP_RING_BUFFER_HPP
#define AGES_AG_EPIC_DSP_RING_BUFFER_HPP

#include <stdint.h>
#include <string.h>

#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

// A FIFO of floats holding up to capacity() samples. `base` is the base its Rel
// offset was carved against (the op state block).
struct RingBuffer {
    Rel<float> data; // slots = capacity + 1
    uint32_t read;
    uint32_t write;

    static uint64_t state_bytes(uint32_t capacity) { return ((uint64_t)capacity + 1) * sizeof(float) + 16; }
    void init(Carver& carver, uint32_t capacity)
    {
        data = carver.take<float>(capacity + 1);
        read = 0;
        write = 0;
    }

    uint32_t slots() const { return data.count; }
    uint32_t capacity() const { return data.count - 1; }
    uint32_t num() const { return write >= read ? write - read : slots() - read + write; }
    uint32_t remainder() const { return slots() - num() - 1; }
    void clear() { read = write = 0; }

    // The pushes and pops return the number of samples moved.
    int32_t push(void* base, const float* in, uint32_t count)
    {
        float* dest = data.get(base);
        const uint32_t to_copy = count < remainder() ? count : remainder();
        const uint32_t first = to_copy < slots() - write ? to_copy : slots() - write;
        memcpy(dest + write, in, sizeof(float) * first);
        memcpy(dest, in + first, sizeof(float) * (to_copy - first));
        write = (write + to_copy) % slots();
        return (int32_t)to_copy;
    }
    int32_t push_zeros(void* base, uint32_t count)
    {
        float* dest = data.get(base);
        const uint32_t to_zero = count < remainder() ? count : remainder();
        for (uint32_t i = 0; i < to_zero; ++i) {
            dest[write] = 0.f;
            if (++write == slots()) write = 0;
        }
        return (int32_t)to_zero;
    }
    bool push_one(void* base, float value) { return push(base, &value, 1) == 1; }

    int32_t peek(const void* base, float* out, uint32_t count) const
    {
        const float* src = data.get(base);
        const uint32_t to_copy = count < num() ? count : num();
        const uint32_t first = to_copy < slots() - read ? to_copy : slots() - read;
        memcpy(out, src + read, sizeof(float) * first);
        memcpy(out + first, src, sizeof(float) * (to_copy - first));
        return (int32_t)to_copy;
    }
    // Sample `index` counting from the oldest (index < num()).
    float at(const void* base, uint32_t index) const
    {
        uint32_t i = read + index;
        if (i >= slots()) i -= slots();
        return data.get(base)[i];
    }
    int32_t pop(const void* base, float* out, uint32_t count)
    {
        const int32_t n = peek(base, out, count);
        read = (read + (uint32_t)n) % slots();
        return n;
    }
    int32_t pop(uint32_t count)
    {
        const uint32_t n = count < num() ? count : num();
        read = (read + n) % slots();
        return (int32_t)n;
    }
    float pop_one(const void* base)
    {
        if (!num()) return 0.f;
        const float value = data.get(base)[read];
        if (++read == slots()) read = 0;
        return value;
    }
    // Makes num() == count, keeping the newest samples (or the oldest).
    void set_num(uint32_t count, bool retain_oldest = false)
    {
        if (count > capacity()) count = capacity();
        if (retain_oldest) {
            write = (read + count) % slots();
        } else {
            int64_t r = (int64_t)write - (int64_t)count;
            if (r < 0) r += slots();
            read = (uint32_t)r;
        }
    }
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
