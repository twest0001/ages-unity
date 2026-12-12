// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// SHA-256 (FIPS 180-4), for naming render outputs.
#ifndef AGES_AG_TOOLS_SHA256_HPP
#define AGES_AG_TOOLS_SHA256_HPP

#include <stddef.h>
#include <stdint.h>

#include <string>

namespace ages {
namespace ag {
namespace tools {

inline std::string sha256_hex(const void* data, size_t size)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rot = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    const uint64_t bits = (uint64_t)size * 8;
    const uint64_t blocks = (size + 8) / 64 + 1;
    for (uint64_t b = 0; b < blocks; ++b) {
        uint32_t w[64] = {};
        for (uint32_t i = 0; i < 64; ++i) {
            const uint64_t at = b * 64 + i;
            uint8_t v = 0;
            if (at < size) v = bytes[at];
            else if (at == size) v = 0x80;
            else if (b == blocks - 1 && i >= 56) v = (uint8_t)(bits >> (8 * (63 - i)));
            w[i / 4] |= (uint32_t)v << (24 - 8 * (i % 4));
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a[8];
        for (int i = 0; i < 8; ++i) a[i] = h[i];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = rot(a[4], 6) ^ rot(a[4], 11) ^ rot(a[4], 25);
            const uint32_t ch = (a[4] & a[5]) ^ (~a[4] & a[6]);
            const uint32_t t1 = a[7] + s1 + ch + k[i] + w[i];
            const uint32_t s0 = rot(a[0], 2) ^ rot(a[0], 13) ^ rot(a[0], 22);
            const uint32_t t2 = s0 + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
            for (int j = 7; j > 0; --j) a[j] = a[j - 1];
            a[4] += t1;
            a[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i) h[i] += a[i];
    }
    std::string out;
    for (int i = 0; i < 32; ++i) {
        const uint8_t v = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
        out += "0123456789abcdef"[v >> 4];
        out += "0123456789abcdef"[v & 15];
    }
    return out;
}

} // namespace tools
} // namespace ag
} // namespace ages

#endif
