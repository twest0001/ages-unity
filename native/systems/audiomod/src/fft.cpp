// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/fft.hpp"

#include <math.h>

namespace ages {
namespace am {

void fft_twiddles(uint32_t size, float* cosines, float* sines)
{
    for (uint32_t i = 0; i < size / 2; ++i) {
        const double angle = -6.283185307179586 * double(i) / double(size);
        cosines[i] = float(cos(angle));
        sines[i] = float(sin(angle));
    }
}

void fft_forward(uint32_t size, const float* cosines, const float* sines, float* real, float* imag)
{
    for (uint32_t i = 1, j = 0; i < size; ++i) {
        uint32_t bit = size >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) {
            const float r = real[i];
            real[i] = real[j];
            real[j] = r;
            const float m = imag[i];
            imag[i] = imag[j];
            imag[j] = m;
        }
    }
    for (uint32_t span = 2; span <= size; span <<= 1) {
        const uint32_t half = span >> 1;
        const uint32_t stride = size / span;
        for (uint32_t base = 0; base < size; base += span)
            for (uint32_t k = 0; k < half; ++k) {
                const float c = cosines[k * stride], s = sines[k * stride];
                const uint32_t a = base + k, b = a + half;
                const float r = real[b] * c - imag[b] * s;
                const float m = real[b] * s + imag[b] * c;
                real[b] = real[a] - r;
                imag[b] = imag[a] - m;
                real[a] += r;
                imag[a] += m;
            }
    }
}

}  // namespace am
}  // namespace ages
