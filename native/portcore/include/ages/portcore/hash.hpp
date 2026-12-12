// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// GetTypeHash for built-in types and HashCombine. Hash values never decide
// iteration order (TSet/TMap iterate by element index), so they only need to be
// the same on every platform.
#ifndef AGES_PORTCORE_HASH_HPP
#define AGES_PORTCORE_HASH_HPP

#include "ages/portcore/templates.hpp"

inline uint32 HashCombine(uint32 A, uint32 C)
{
    uint32 B = 0x9e3779b9;
    A += B;
    A -= B; A -= C; A ^= (C >> 13);
    B -= C; B -= A; B ^= (A << 8);
    C -= A; C -= B; C ^= (B >> 13);
    A -= B; A -= C; A ^= (C >> 12);
    B -= C; B -= A; B ^= (A << 16);
    C -= A; C -= B; C ^= (B >> 5);
    A -= B; A -= C; A ^= (C >> 3);
    B -= C; B -= A; B ^= (A << 10);
    C -= A; C -= B; C ^= (B >> 15);
    return C;
}
inline uint32 HashCombineFast(uint32 A, uint32 B) { return A ^ (B + 0x9e3779b9 + (A << 6) + (A >> 2)); }

inline uint32 GetTypeHash(int32 v) { return (uint32)v; }
inline uint32 GetTypeHash(uint32 v) { return v; }
inline uint32 GetTypeHash(int8 v) { return (uint32)v; }
inline uint32 GetTypeHash(uint8 v) { return v; }
inline uint32 GetTypeHash(char v) { return (uint32)(uint8)v; }
inline uint32 GetTypeHash(int16 v) { return (uint32)v; }
inline uint32 GetTypeHash(uint16 v) { return v; }
inline uint32 GetTypeHash(bool v) { return v ? 1u : 0u; }
inline uint32 ages_hash_u64(uint64 v) { return (uint32)v + ((uint32)(v >> 32) * 23); }
inline uint32 GetTypeHash(long v) { return ages_hash_u64((uint64)v); }
inline uint32 GetTypeHash(unsigned long v) { return ages_hash_u64((uint64)v); }
inline uint32 GetTypeHash(long long v) { return ages_hash_u64((uint64)v); }
inline uint32 GetTypeHash(unsigned long long v) { return ages_hash_u64((uint64)v); }
inline uint32 GetTypeHash(float v)
{
    uint32 bits;
    memcpy(&bits, &v, 4);
    return bits;
}
inline uint32 GetTypeHash(double v)
{
    uint64 bits;
    memcpy(&bits, &v, 8);
    return ages_hash_u64(bits);
}
template <class T, std::enable_if_t<std::is_enum_v<T>, int> = 0>
inline uint32 GetTypeHash(T v)
{
    return ages_hash_u64((uint64)v);
}
inline uint32 PointerHash(const void* p) { return ages_hash_u64((uint64)(uintptr_t)p >> 4); }
template <class T>
inline uint32 GetTypeHash(T* p)
{
    return PointerHash(p);
}

#endif
