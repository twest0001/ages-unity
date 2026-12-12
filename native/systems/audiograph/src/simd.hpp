// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Four floats at a time with the compiler's vector types: SSE on x86, NEON on ARM,
// scalar code where there is neither. Each lane does exactly what the scalar code
// does (-ffp-contract=off keeps products and sums apart), so a loop written with
// these gives the same bits as the one-at-a-time loop it replaces.
#ifndef AGES_AG_SIMD_HPP
#define AGES_AG_SIMD_HPP

#include <stdint.h>

namespace ages {
namespace ag {
namespace simd {

typedef float Float4 __attribute__((vector_size(16)));
typedef int32_t Int4 __attribute__((vector_size(16)));

inline Float4 load(const float* p) // any alignment
{
    Float4 v;
    __builtin_memcpy(&v, p, sizeof v);
    return v;
}
inline void store(float* p, Float4 v) { __builtin_memcpy(p, &v, sizeof v); }
inline Float4 splat(float x) { return Float4{x, x, x, x}; }

} // namespace simd
} // namespace ag
} // namespace ages

#endif
