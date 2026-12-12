// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/PerlinNoise.cpp
//           Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp (FMath::PerlinNoise1D, FMathPerlinHelpers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Implementation of 1D Perlin noise based on Ken Perlin's improved version
// https://mrl.nyu.edu/~perlin/noise/ (Engine/Shaders/Private/Random3.tps).
//
// Changes from 5.9.0: only the 1D noise and its helpers; TArrayView -> pointer + count.
#include "epic/dsp/perlin_noise.hpp"

#include "epic/dsp/dsp_math.hpp"

namespace ages {
namespace ag {
namespace dsp {

namespace {

// random permutation of 256 numbers, repeated 2x
constexpr uint8_t kPermutation[512] = {
    63, 9, 212, 205, 31, 128, 72, 59, 137, 203, 195, 170, 181, 115, 165, 40,
    116, 139, 175, 225, 132, 99, 222, 2, 41, 15, 197, 93, 169, 90, 228, 43,
    221, 38, 206, 204, 73, 17, 97, 10, 96, 47, 32, 138, 136, 30, 219, 78,
    224, 13, 193, 88, 134, 211, 7, 112, 176, 19, 106, 83, 75, 217, 85, 0,
    98, 140, 229, 80, 118, 151, 117, 251, 103, 242, 81, 238, 172, 82, 110, 4,
    227, 77, 243, 46, 12, 189, 34, 188, 200, 161, 68, 76, 171, 194, 57, 48,
    247, 233, 51, 105, 5, 23, 42, 50, 216, 45, 239, 148, 249, 84, 70, 125,
    108, 241, 62, 66, 64, 240, 173, 185, 250, 49, 6, 37, 26, 21, 244, 60,
    223, 255, 16, 145, 27, 109, 58, 102, 142, 253, 120, 149, 160, 124, 156, 79,
    186, 135, 127, 14, 121, 22, 65, 54, 153, 91, 213, 174, 24, 252, 131, 192,
    190, 202, 208, 35, 94, 231, 56, 95, 183, 163, 111, 147, 25, 67, 36, 92,
    236, 71, 166, 1, 187, 100, 130, 143, 237, 178, 158, 104, 184, 159, 177, 52,
    214, 230, 119, 87, 114, 201, 179, 198, 3, 248, 182, 39, 11, 152, 196, 113,
    20, 232, 69, 141, 207, 234, 53, 86, 180, 226, 74, 150, 218, 29, 133, 8,
    44, 123, 28, 146, 89, 101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129,
    33, 18, 209, 61, 191, 199, 157, 245, 55, 164, 167, 215, 246, 144, 107, 235,
    63, 9, 212, 205, 31, 128, 72, 59, 137, 203, 195, 170, 181, 115, 165, 40,
    116, 139, 175, 225, 132, 99, 222, 2, 41, 15, 197, 93, 169, 90, 228, 43,
    221, 38, 206, 204, 73, 17, 97, 10, 96, 47, 32, 138, 136, 30, 219, 78,
    224, 13, 193, 88, 134, 211, 7, 112, 176, 19, 106, 83, 75, 217, 85, 0,
    98, 140, 229, 80, 118, 151, 117, 251, 103, 242, 81, 238, 172, 82, 110, 4,
    227, 77, 243, 46, 12, 189, 34, 188, 200, 161, 68, 76, 171, 194, 57, 48,
    247, 233, 51, 105, 5, 23, 42, 50, 216, 45, 239, 148, 249, 84, 70, 125,
    108, 241, 62, 66, 64, 240, 173, 185, 250, 49, 6, 37, 26, 21, 244, 60,
    223, 255, 16, 145, 27, 109, 58, 102, 142, 253, 120, 149, 160, 124, 156, 79,
    186, 135, 127, 14, 121, 22, 65, 54, 153, 91, 213, 174, 24, 252, 131, 192,
    190, 202, 208, 35, 94, 231, 56, 95, 183, 163, 111, 147, 25, 67, 36, 92,
    236, 71, 166, 1, 187, 100, 130, 143, 237, 178, 158, 104, 184, 159, 177, 52,
    214, 230, 119, 87, 114, 201, 179, 198, 3, 248, 182, 39, 11, 152, 196, 113,
    20, 232, 69, 141, 207, 234, 53, 86, 180, 226, 74, 150, 218, 29, 133, 8,
    44, 123, 28, 146, 89, 101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129,
    33, 18, 209, 61, 191, 199, 157, 245, 55, 164, 167, 215, 246, 144, 107, 235,
};

float grad1(int32_t hash, float x)
{
    // Slicing Perlin's 3D improved noise would give us only scales of -1, 0 and 1; this looks pretty bad so let's use a different sampling
    constexpr float kScales[16] = {-1.0f, -7 / 8.f, -6 / 8.f, -5 / 8.f, -4 / 8.f, -3 / 8.f, -2 / 8.f, -1 / 8.f,
                                   1 / 8.f, 2 / 8.f, 3 / 8.f, 4 / 8.f, 5 / 8.f, 6 / 8.f, 7 / 8.f, 1.0f};
    return kScales[hash & 15] * x;
}

// Curve w/ second derivative vanishing at 0 and 1, from Perlin's improved noise paper
inline float smooth_curve(float x) { return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f); }

} // namespace

float perlin_noise_1d(float x)
{
    const float x_floor = floor_of(x);
    // 5.9 casts the floor to int32; a NaN or out-of-range value is made 0 here.
    const int32_t xi = (abs_of(x_floor) < 2147483520.0f) ? ((int32_t)x_floor & 255) : 0;
    x -= x_floor;
    const float xm1 = x - 1.0f;
    const int32_t a = kPermutation[xi];
    const int32_t b = kPermutation[xi + 1];
    const float u = smooth_curve(x);
    // 2.0 factor to ensure (-1, 1) range
    return 2.0f * lerp(grad1(a, x), grad1(b, xm1), u);
}

float perlin_value_noise_1d(float x, int32_t num_octaves)
{
    float frequency = 1.f;
    float noise_sum = 0.f;
    float normalize_range = 0;
    for (int32_t octave = 0; octave < num_octaves; octave++, frequency *= 2.f) {
        const float frequency_reciprocal = 1.f / frequency;
        noise_sum += (perlin_noise_1d(x * frequency) * frequency_reciprocal);
        normalize_range += frequency_reciprocal;
    }
    return normalize_range > 0.f ? noise_sum / normalize_range : 0.f;
}

void perlin_value_noise_1d_buffer(const float* x, float offset, int32_t num_octaves, float* out, int32_t num)
{
    for (int32_t i = 0; i < num; ++i) out[i] = perlin_value_noise_1d(x[i] + offset, num_octaves);
}

} // namespace dsp
} // namespace ag
} // namespace ages
