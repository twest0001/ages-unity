// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/core/blob.hpp"

#include <stddef.h>
#include <string.h>

#if defined(__x86_64__)
#include <cpuid.h>
#include <emmintrin.h>
#include <wmmintrin.h>
#endif

namespace ages {
namespace {

// Slice-by-8: v[0] is the usual byte table, v[k] advances it by k zero bytes.
struct CrcTable {
    uint32_t v[8][256];
    constexpr CrcTable() : v{}
    {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            v[0][i] = c;
        }
        for (int t = 1; t < 8; ++t)
            for (uint32_t i = 0; i < 256; ++i) v[t][i] = v[0][v[t - 1][i] & 0xFFu] ^ (v[t - 1][i] >> 8);
    }
};
constexpr CrcTable kCrc{};  // built at compile time: no static constructor

constexpr uint64_t kHeaderSize = sizeof(ages_state_header);
constexpr uint64_t kChunkSize = sizeof(ages_state_chunk);
constexpr uint64_t kMaxBlob = 0x7FFFFFF0u;

uint64_t pad8(uint64_t n) { return (n + 7u) & ~uint64_t(7); }

bool name_fits(const char* name) { return name && strnlen(name, 16) < 16; }

#if defined(__x86_64__)
// Folding with carry-less multiplication (Intel, "Fast CRC computation for
// generic polynomials using PCLMULQDQ"): 16 bytes that are further along absorb
// an earlier 16, so a long run shrinks to 16 bytes with the same CRC.
bool has_pclmul()
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    return __get_cpuid(1, &a, &b, &c, &d) && (c & bit_PCLMUL);
}

__attribute__((target("pclmul"))) inline __m128i fold_into(__m128i x, __m128i k, const uint8_t* next)
{
    const __m128i lo = _mm_clmulepi64_si128(x, k, 0x00), hi = _mm_clmulepi64_si128(x, k, 0x11);
    return _mm_xor_si128(_mm_xor_si128(lo, hi), _mm_loadu_si128(reinterpret_cast<const __m128i*>(next)));
}

// `size` is at least 64 and a multiple of 16; `c` is the running (inverted) value.
// A CRC of `out` started from zero equals one of the input started from `c`.
__attribute__((target("pclmul"))) void fold_blocks(const uint8_t* p, uint64_t size, uint32_t c, uint8_t out[16])
{
    const __m128i across64 = _mm_set_epi64x(0x01c6e41596, 0x0154442bd4);
    const __m128i across16 = _mm_set_epi64x(0x00ccaa009e, 0x01751997d0);
    __m128i x[4];
    for (int i = 0; i < 4; ++i) x[i] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16 * i));
    x[0] = _mm_xor_si128(x[0], _mm_cvtsi32_si128(int(c)));
    for (p += 64, size -= 64; size >= 64; p += 64, size -= 64)
        for (int i = 0; i < 4; ++i) x[i] = fold_into(x[i], across64, p + 16 * i);
    uint8_t held[16];
    for (int i = 1; i < 4; ++i) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(held), x[i]);
        x[0] = fold_into(x[0], across16, held);
    }
    for (; size >= 16; p += 16, size -= 16) x[0] = fold_into(x[0], across16, p);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(out), x[0]);
}
#endif

// The table walk, on the running (inverted) value.
uint32_t crc_tables(const uint8_t* p, uint64_t size, uint32_t c)
{
    for (; size >= 8; p += 8, size -= 8) {  // little-endian targets only
        uint32_t lo, hi;
        memcpy(&lo, p, 4);
        memcpy(&hi, p + 4, 4);
        lo ^= c;
        c = kCrc.v[7][lo & 0xFFu] ^ kCrc.v[6][(lo >> 8) & 0xFFu] ^ kCrc.v[5][(lo >> 16) & 0xFFu] ^ kCrc.v[4][lo >> 24]
            ^ kCrc.v[3][hi & 0xFFu] ^ kCrc.v[2][(hi >> 8) & 0xFFu] ^ kCrc.v[1][(hi >> 16) & 0xFFu] ^ kCrc.v[0][hi >> 24];
    }
    for (uint64_t i = 0; i < size; ++i) c = kCrc.v[0][(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c;
}

}  // namespace

uint32_t crc32(const void* data, uint64_t size, uint32_t seed)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~seed;
#if defined(__x86_64__)
    if (size >= 256 && has_pclmul()) {
        const uint64_t whole = size & ~uint64_t(15);
        uint8_t folded[16];
        fold_blocks(p, whole, c, folded);
        c = crc_tables(folded, sizeof folded, 0);
        p += whole;
        size -= whole;
    }
#endif
    return ~crc_tables(p, size, c);
}

/* ---- writer --------------------------------------------------------------- */

BlobWriter::BlobWriter(Host host, const char* system, uint32_t schema) : buf_(host, AGES_MEM_TEMP)
{
    if (!name_fits(system)) {
        error_ = AGES_ERR_INVALID_ARG;
        return;
    }
    ages_state_header header = {};
    header.magic = AGES_STATE_MAGIC;
    header.format = AGES_STATE_FORMAT;
    header.schema = schema;
    memcpy(header.system, system, strlen(system));
    if (!buf_.append(reinterpret_cast<const uint8_t*>(&header), sizeof header))
        error_ = AGES_ERR_OUT_OF_MEMORY;
}

void BlobWriter::reserve(uint64_t size)
{
    // A failure here is not an error: the writes still grow the buffer.
    if (ok() && size <= kMaxBlob) (void)buf_.reserve(uint32_t(size));
}

bool BlobWriter::fail(ages_result r)
{
    if (error_ == AGES_OK) error_ = r;
    return false;
}

bool BlobWriter::begin_chunk(uint32_t tag, uint32_t version, uint32_t flags)
{
    if (!ok()) return false;
    if (chunk_at_) return fail(AGES_ERR_STATE);
    ages_state_chunk chunk = {};
    chunk.tag = tag;
    chunk.version = version;
    chunk.flags = flags;
    const uint32_t at = buf_.size();
    if (!buf_.append(reinterpret_cast<const uint8_t*>(&chunk), sizeof chunk)) return fail(AGES_ERR_OUT_OF_MEMORY);
    chunk_at_ = at;
    ++chunk_count_;
    return true;
}

bool BlobWriter::write(const void* data, uint64_t size)
{
    if (!ok()) return false;
    if (!chunk_at_) return fail(AGES_ERR_STATE);
    if (size == 0) return true;
    if (!data) return fail(AGES_ERR_INVALID_ARG);
    if (size > kMaxBlob - buf_.size()) return fail(AGES_ERR_OUT_OF_MEMORY);
    if (!buf_.append(static_cast<const uint8_t*>(data), uint32_t(size))) return fail(AGES_ERR_OUT_OF_MEMORY);
    return true;
}

bool BlobWriter::end_chunk()
{
    if (!ok()) return false;
    if (!chunk_at_) return fail(AGES_ERR_STATE);
    const uint64_t payload = buf_.size() - chunk_at_ - kChunkSize;
    memcpy(buf_.data() + chunk_at_ + offsetof(ages_state_chunk, size), &payload, sizeof payload);
    if (!buf_.resize(uint32_t(pad8(buf_.size())))) return fail(AGES_ERR_OUT_OF_MEMORY);
    chunk_at_ = 0;
    return true;
}

ages_result BlobWriter::finish(const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    if (error_ != AGES_OK) return error_;
    if (chunk_at_) return AGES_ERR_STATE;
    const uint64_t total = buf_.size();
    const uint32_t crc = crc32(buf_.data() + kHeaderSize, total - kHeaderSize);
    memcpy(buf_.data() + offsetof(ages_state_header, chunk_count), &chunk_count_, sizeof chunk_count_);
    memcpy(buf_.data() + offsetof(ages_state_header, total_size), &total, sizeof total);
    memcpy(buf_.data() + offsetof(ages_state_header, crc32), &crc, sizeof crc);
    return out->write(out->user, buf_.data(), total);
}

/* ---- reader --------------------------------------------------------------- */

ages_result BlobReader::open(const void* data, uint64_t size, const char* system)
{
    *this = BlobReader();
    if (!data || size < kHeaderSize || size > kMaxBlob || size % 8 != 0 || !name_fits(system))
        return AGES_ERR_CORRUPT_DATA;

    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    ages_state_header header;
    memcpy(&header, bytes, sizeof header);
    char expected[16] = {};
    memcpy(expected, system, strlen(system));
    if (header.magic != AGES_STATE_MAGIC || header.format != AGES_STATE_FORMAT || header.total_size != size ||
        header.flags != 0 || memcmp(header.system, expected, sizeof expected) != 0 ||
        header.crc32 != crc32(bytes + kHeaderSize, size - kHeaderSize))
        return AGES_ERR_CORRUPT_DATA;

    // Walk every chunk header once, so next_chunk() cannot fail later.
    uint64_t at = kHeaderSize;
    for (uint32_t i = 0; i < header.chunk_count; ++i) {
        if (size - at < kChunkSize) return AGES_ERR_CORRUPT_DATA;
        ages_state_chunk chunk;
        memcpy(&chunk, bytes + at, sizeof chunk);
        at += kChunkSize;
        if (chunk.size > size - at || pad8(chunk.size) > size - at) return AGES_ERR_CORRUPT_DATA;
        at += pad8(chunk.size);
    }
    if (at != size) return AGES_ERR_CORRUPT_DATA;

    data_ = bytes;
    size_ = size;
    schema_ = header.schema;
    chunk_count_ = header.chunk_count;
    rewind();
    return AGES_OK;
}

void BlobReader::rewind()
{
    chunks_left_ = chunk_count_;
    next_ = kHeaderSize;
    at_ = end_ = 0;
}

bool BlobReader::next_chunk(ages_state_chunk* out)
{
    if (!out || chunks_left_ == 0) {
        at_ = end_ = 0;
        return false;
    }
    memcpy(out, data_ + next_, sizeof *out);
    at_ = next_ + kChunkSize;
    end_ = at_ + out->size;
    next_ = at_ + pad8(out->size);
    --chunks_left_;
    return true;
}

ages_result BlobReader::read(void* out, uint64_t size)
{
    if (size == 0) return AGES_OK;
    if (!out || size > end_ - at_) return AGES_ERR_CORRUPT_DATA;
    memcpy(out, data_ + at_, size);
    at_ += size;
    return AGES_OK;
}

}  // namespace ages
