// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_util.cpp - utilities and compression (AGES own code, MIT).
#include "replay_internal.hpp"
#include "test_host.h"

using namespace ages::replay;

// crc32 against the bit-by-bit definition, at every length and alignment of the 8-byte path.
static void test_crc() {
    uint8_t buf[80];
    for (int i = 0; i < 80; ++i) buf[i] = (uint8_t)(i * 37 + 11);
    for (uint32_t start = 0; start < 8; ++start)
        for (uint32_t len = 0; len <= 64; ++len) {
            uint32_t c = ~0u;
            for (uint32_t i = 0; i < len; ++i) {
                c ^= buf[start + i];
                for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            T_CHECK(crc32(buf + start, len) == ~c);
        }
}

static void test_reader() {
    {
        const uint8_t eleven[11] = {0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00};
        Reader r(eleven, sizeof eleven);
        T_CHECK(r.uleb() == 0 && !r.ok);
    }
    {
        const uint8_t overflow[10] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02};
        Reader r(overflow, sizeof overflow);
        r.uleb();
        T_CHECK(!r.ok);
    }
    {
        const uint8_t max[10] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01};
        Reader r(max, sizeof max);
        T_CHECK(r.uleb() == ~0ull && r.ok);
    }
    {
        const uint8_t four[4] = {1, 0, 0, 0};
        Reader r(four, sizeof four);
        T_CHECK(r.u64() == 0 && !r.ok);
        T_CHECK(r.u8() == 0 && r.u32() == 0 && !r.ok && r.remaining() == 0); // sticky
    }
    {
        const uint8_t s[3] = {5, 'a', 'b'};
        Reader r(s, sizeof s);
        const char* p;
        uint32_t n;
        T_CHECK(!r.str(&p, &n, 255) && !r.ok);
        Reader r2(s, sizeof s);
        T_CHECK(r2.uleb32(4) == 0 && !r2.ok);
    }
    Buf b;
    b.host = test_host();
    const uint64_t values[] = {0, 1, 127, 128, 300, 1ull << 32, ~0ull};
    for (uint64_t v : values) T_CHECK(put_uleb(b, v));
    T_CHECK(put_str(b, "hey", 3));
    Reader r(b.data, b.size);
    for (uint64_t v : values) T_CHECK(r.uleb() == v);
    const char* p;
    uint32_t n;
    T_CHECK(r.str(&p, &n, 3) && n == 3 && memcmp(p, "hey", 3) == 0 && r.remaining() == 0);
    // appending from inside the buffer survives the reallocation
    for (int i = 0; i < 10; ++i) T_CHECK(b.append(b.data, b.size));
    b.release();
}

static void test_handles() {
    HandlePool pool;
    pool.generation.b.host = pool.free_list.b.host = pool.items.b.host = test_host();
    int a = 1, c = 2;
    uint64_t ha = 0, hc = 0;
    T_CHECK(pool.alloc(&a, &ha) && ha != 0);
    T_CHECK(pool.get(ha) == &a);
    T_CHECK(pool.get(0) == nullptr && pool.get(ha + 5) == nullptr);
    T_CHECK(pool.release(ha) && !pool.release(ha));
    T_CHECK(pool.get(ha) == nullptr);
    T_CHECK(pool.alloc(&c, &hc));
    T_CHECK((uint32_t)hc == (uint32_t)ha && hc != ha); // same index, new generation
    T_CHECK(pool.get(ha) == nullptr && pool.get(hc) == &c);
    pool.generation.release();
    pool.free_list.release();
    pool.items.release();
}

static void test_zstd() {
    const ages_host_api* host = test_host();
    Buf src, packed, out;
    src.host = packed.host = out.host = host;
    T_CHECK(src.resize(300000));
    uint32_t x = 1;
    for (uint64_t i = 0; i < src.size; ++i) {
        x = x * 1664525u + 1013904223u;
        src.data[i] = (i / 1000) % 2 ? (uint8_t)(x >> 24) : (uint8_t)(i % 7);
    }
    T_CHECK_OK(zcompress(host, 3, src.data, src.size, packed));
    T_CHECK(packed.size < src.size);
    T_CHECK_OK(zdecompress(host, packed.data, packed.size, src.size, out));
    T_CHECK(out.size == src.size && memcmp(out.data, src.data, src.size) == 0);
    T_CHECK(zdecompress(host, packed.data, packed.size, src.size - 1, out) == AGES_ERR_CORRUPT_DATA);
    T_CHECK(zdecompress(host, packed.data, packed.size - 1, src.size, out) == AGES_ERR_CORRUPT_DATA);
    T_CHECK(packed.append("x", 1)); // trailing bytes: not "one frame"
    T_CHECK(zdecompress(host, packed.data, packed.size, src.size, out) == AGES_ERR_CORRUPT_DATA);

    // ratio > 64
    packed.clear();
    memset(src.data, 0, src.size);
    T_CHECK_OK(zcompress(host, 3, src.data, src.size, packed));
    T_CHECK(src.size > packed.size * 64);
    T_CHECK(zdecompress(host, packed.data, packed.size, src.size, out) == AGES_ERR_CORRUPT_DATA);

    // allocation failures are reported, not crashed on
    for (int i = 0; i < 6; ++i) {
        packed.release();
        test_host_fail_alloc_after(i);
        const ages_result r = zcompress(host, 3, src.data, 1000, packed);
        test_host_fail_alloc_after(-1);
        T_CHECK(r == AGES_OK || r == AGES_ERR_OUT_OF_MEMORY);
    }
    src.release();
    packed.release();
    out.release();
}

int main() {
    T_CHECK(crc32("123456789", 9) == 0xCBF43926u);
    T_CHECK(crc32("56789", 5, crc32("1234", 4)) == 0xCBF43926u);
    test_crc();
    test_reader();
    test_handles();
    test_zstd();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("test_util");
}
