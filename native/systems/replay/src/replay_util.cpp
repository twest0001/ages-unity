// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_util.cpp - host memory, logging, CRC-32, buffers, handles, LEB128 (AGES own code, MIT).
#include "replay_internal.hpp"

#include <stdarg.h>
#include <stdio.h>

namespace ages {
namespace replay {

void* mem_alloc(const ages_host_api* host, uint64_t size, uint32_t tag) {
    if (!host || !host->mem_alloc || size == 0 || size > (1ull << 40)) return nullptr;
    return host->mem_alloc(host->user, size, 16, tag);
}

void mem_free(const ages_host_api* host, void* ptr) {
    if (host && host->mem_free && ptr) host->mem_free(host->user, ptr);
}

void log(const ages_host_api* host, int32_t level, const char* fmt, ...) {
    if (!host || !host->log) return;
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    host->log(host->user, level, "replay", msg);
}

namespace {
// Slice-by-8 tables: t[k][b] is the CRC of byte b followed by k zero bytes.
struct CrcTable {
    uint32_t t[8][256];
};
constexpr CrcTable make_crc_table() {
    CrcTable c{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t v = i;
        for (int k = 0; k < 8; ++k) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
        c.t[0][i] = v;
    }
    for (uint32_t k = 1; k < 8; ++k)
        for (uint32_t i = 0; i < 256; ++i) c.t[k][i] = (c.t[k - 1][i] >> 8) ^ c.t[0][c.t[k - 1][i] & 0xff];
    return c;
}
constexpr CrcTable kCrc = make_crc_table();
} // namespace

uint32_t crc32(const void* data, uint64_t size, uint32_t seed) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~seed;
    for (; size >= 8; p += 8, size -= 8) { // little-endian, as the format is
        uint64_t w;
        memcpy(&w, p, 8);
        w ^= c;
        c = kCrc.t[7][w & 0xff] ^ kCrc.t[6][(w >> 8) & 0xff] ^ kCrc.t[5][(w >> 16) & 0xff] ^
            kCrc.t[4][(w >> 24) & 0xff] ^ kCrc.t[3][(w >> 32) & 0xff] ^ kCrc.t[2][(w >> 40) & 0xff] ^
            kCrc.t[1][(w >> 48) & 0xff] ^ kCrc.t[0][w >> 56];
    }
    for (; size; ++p, --size) c = kCrc.t[0][(c ^ *p) & 0xff] ^ (c >> 8);
    return ~c;
}

// ---- Buf --------------------------------------------------------------------

bool Buf::reserve(uint64_t n) {
    if (n <= cap) return true;
    if (n > (1ull << 40)) return false;
    uint64_t next = cap ? cap * 2 : 64;
    if (next < n) next = n;
    uint8_t* p = static_cast<uint8_t*>(mem_alloc(host, next, tag));
    if (!p && next > n) { next = n; p = static_cast<uint8_t*>(mem_alloc(host, next, tag)); }
    if (!p) return false;
    if (size) memcpy(p, data, size);
    mem_free(host, data);
    data = p;
    cap = next;
    return true;
}

bool Buf::append(const void* p, uint64_t n) {
    if (n == 0) return true;
    if (n > (1ull << 40) - size) return false;
    // p may point into this buffer (e.g. push(arr[0])): keep it valid across the grow.
    const uint8_t* s = static_cast<const uint8_t*>(p);
    const bool inside = data && s >= data && s < data + size;
    const uint64_t off = inside ? (uint64_t)(s - data) : 0;
    if (!reserve(size + n)) return false;
    if (inside) s = data + off;
    memcpy(data + size, s, n);
    size += n;
    return true;
}

bool Buf::resize(uint64_t n) {
    if (n > size) {
        if (!reserve(n)) return false;
        memset(data + size, 0, n - size);
    }
    size = n;
    return true;
}

void Buf::release() {
    mem_free(host, data);
    data = nullptr;
    size = cap = 0;
}

// ---- HandlePool -------------------------------------------------------------
// The owner sets generation.b.host, free_list.b.host and items.b.host before the first alloc.

bool HandlePool::alloc(void* item, uint64_t* out_id) {
    if (!item || !out_id) return false;
    uint32_t index;
    if (free_list.count()) {
        index = free_list[free_list.count() - 1];
        free_list.b.size -= sizeof(uint32_t);
        items[index] = item;
    } else {
        index = generation.count();
        if (index >= 0xFFFFFFFEu) return false;
        // Reserve room in free_list now, so release() can never fail.
        if (!free_list.b.reserve((uint64_t)(index + 1) * sizeof(uint32_t))) return false;
        if (!generation.push(1u)) return false;
        if (!items.push(item)) {
            generation.b.size -= sizeof(uint32_t);
            return false;
        }
    }
    *out_id = ((uint64_t)generation[index] << 32) | (index + 1u);
    return true;
}

void* HandlePool::get(uint64_t id) const {
    const uint32_t low = (uint32_t)id;
    if (low == 0 || low > generation.count()) return nullptr;
    const uint32_t index = low - 1;
    if (generation[index] != (uint32_t)(id >> 32)) return nullptr;
    return items[index];
}

bool HandlePool::release(uint64_t id) {
    if (!get(id)) return false;
    const uint32_t index = (uint32_t)id - 1;
    items[index] = nullptr;
    // An index whose generation counter is exhausted is retired, never reused.
    if (generation[index] != 0xFFFFFFFFu) {
        generation[index] += 1;
        free_list.push(index); // capacity reserved by alloc
    }
    return true;
}

// ---- LEB128 and Reader ------------------------------------------------------

bool put_uleb(Buf& out, uint64_t v) {
    uint8_t tmp[10];
    uint32_t n = 0;
    do {
        uint8_t b = v & 0x7f;
        v >>= 7;
        tmp[n++] = v ? (uint8_t)(b | 0x80) : b;
    } while (v);
    return out.append(tmp, n);
}

bool put_str(Buf& out, const char* s, uint32_t len) {
    return put_uleb(out, len) && out.append(s, len);
}

const uint8_t* Reader::bytes(uint64_t n) {
    if (!ok || n > (uint64_t)(end - p)) { ok = false; return nullptr; }
    const uint8_t* r = p;
    p += n;
    return r;
}

bool Reader::skip(uint64_t n) {
    bytes(n);
    return ok;
}

uint8_t Reader::u8() {
    const uint8_t* s = bytes(1);
    return s ? *s : 0;
}

// The format is little-endian, as are all supported targets (x86-64).
uint32_t Reader::u32() {
    uint32_t v = 0;
    const uint8_t* s = bytes(4);
    if (s) memcpy(&v, s, 4);
    return v;
}

uint64_t Reader::u64() {
    uint64_t v = 0;
    const uint8_t* s = bytes(8);
    if (s) memcpy(&v, s, 8);
    return v;
}

double Reader::f64() {
    double v = 0;
    const uint8_t* s = bytes(8);
    if (s) memcpy(&v, s, 8);
    return v;
}

uint64_t Reader::uleb() {
    uint64_t v = 0;
    for (uint32_t i = 0; i < 10; ++i) {
        const uint8_t b = u8();
        if (!ok) return 0;
        if (i == 9 && b > 1) break; // would overflow 64 bits, or an 11th byte follows
        v |= (uint64_t)(b & 0x7f) << (7 * i);
        if (!(b & 0x80)) return v;
    }
    ok = false;
    return 0;
}

uint32_t Reader::uleb32(uint32_t max_inclusive) {
    const uint64_t v = uleb();
    if (!ok || v > max_inclusive) { ok = false; return 0; }
    return (uint32_t)v;
}

bool Reader::str(const char** out, uint32_t* out_len, uint32_t max_len) {
    const uint32_t len = uleb32(max_len);
    const uint8_t* s = bytes(len);
    if (!ok) return false;
    *out = reinterpret_cast<const char*>(s);
    *out_len = len;
    return true;
}

} // namespace replay
} // namespace ages

// Reached only through a bug (a pure virtual call). Defined here so no libstdc++ is needed.
extern "C" void __cxa_pure_virtual() {
    fputs("ages_replay: pure virtual call\n", stderr);
    __builtin_trap();
}
