// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The floating-point mode rendering runs in: round to nearest, denormals flushed to
// zero. Audio filters decay into denormals, which cost tens of times a normal
// operation; and the output must not depend on how the host's thread is set up.
#ifndef AGES_AG_FP_MODE_HPP
#define AGES_AG_FP_MODE_HPP

#include <stdint.h>

#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace ages {
namespace ag {

// Sets the mode for its lifetime and restores the caller's.
class RenderFpMode {
public:
#if defined(__x86_64__) || defined(_M_X64)
    RenderFpMode() : saved_(_mm_getcsr())
    {
        constexpr uint32_t kFlushToZero = 0x8000, kRounding = 0x6000, kDenormalsAreZero = 0x0040;
        _mm_setcsr(((uint32_t)saved_ & ~kRounding) | kFlushToZero | kDenormalsAreZero);
    }
    ~RenderFpMode() { _mm_setcsr((uint32_t)saved_); }
#elif defined(__aarch64__)
    RenderFpMode()
    {
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(saved_));
        constexpr uint64_t kFlushToZero = 1ull << 24, kRounding = 3ull << 22;
        const uint64_t mode = (saved_ & ~kRounding) | kFlushToZero;
        __asm__ __volatile__("msr fpcr, %0" : : "r"(mode));
    }
    ~RenderFpMode() { __asm__ __volatile__("msr fpcr, %0" : : "r"(saved_)); }
#else
    RenderFpMode() = default;
    ~RenderFpMode() {}
#endif
    RenderFpMode(const RenderFpMode&) = delete;
    RenderFpMode& operator=(const RenderFpMode&) = delete;

private:
    uint64_t saved_ = 0;
};

} // namespace ag
} // namespace ages

#endif
