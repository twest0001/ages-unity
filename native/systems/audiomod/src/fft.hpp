// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// In-place radix-2 complex FFT. No allocation: the caller owns the twiddles.
#ifndef AGES_AM_SRC_FFT_HPP
#define AGES_AM_SRC_FFT_HPP

#include <stdint.h>

namespace ages {
namespace am {

/* `size` is a power of two; fills size / 2 cosine and size / 2 sine values. */
void fft_twiddles(uint32_t size, float* cosines, float* sines);

/* Forward transform without scaling. */
void fft_forward(uint32_t size, const float* cosines, const float* sines, float* real, float* imag);

}  // namespace am
}  // namespace ages

#endif
