// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// A seeded two-channel noise field that repeats every 1.0 in u and v. The
// turbulence pass samples it where an engine would sample a noise texture.
#ifndef AGES_WIND_NOISE_HPP
#define AGES_WIND_NOISE_HPP

#include <stdint.h>

namespace ages {
namespace wind {

// out_a and out_b are in [-1, 1]. Stateless; any finite u and v.
void noise2(float u, float v, uint32_t seed, float* out_a, float* out_b);

}  // namespace wind
}  // namespace ages

#endif
