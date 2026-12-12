// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_compress.cpp - zstd on host memory, with the untrusted-input limits of DESIGN 11.1
// (AGES own code, MIT).
#define ZSTD_STATIC_LINKING_ONLY // custom allocator and frame-header parsing
#include "replay_internal.hpp"

#include "ages/ages_replay_format.h"
#include "zstd.h"
#include "zstd_errors.h"

namespace ages {
namespace replay {
namespace {

constexpr uint32_t kWindowLogMax = 27;

void* zalloc(void* opaque, size_t size) {
    return mem_alloc(static_cast<const ages_host_api*>(opaque), size, AGES_MEM_TEMP);
}
void zfree(void* opaque, void* ptr) {
    mem_free(static_cast<const ages_host_api*>(opaque), ptr);
}
ZSTD_customMem custom_mem(const ages_host_api* host) {
    ZSTD_customMem m = {zalloc, zfree, const_cast<ages_host_api*>(host)};
    return m;
}

ages_result map_error(size_t code) {
    return ZSTD_getErrorCode(code) == ZSTD_error_memory_allocation ? AGES_ERR_OUT_OF_MEMORY
                                                                   : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result zcompress(const ages_host_api* host, int32_t level, const void* src, uint64_t size, Buf& out) {
    if (!host || (!src && size) || size > AGES_REPLAY_MAX_CHUNK_BYTES) return AGES_ERR_INVALID_ARG;
    if (level == 0) level = 3;
    if (level < 1) level = 1;
    if (level > 19) level = 19;
    const size_t bound = ZSTD_compressBound((size_t)size);
    if (!out.reserve(out.size + bound)) return AGES_ERR_OUT_OF_MEMORY;
    ZSTD_CCtx* cctx = ZSTD_createCCtx_advanced(custom_mem(host));
    if (!cctx) return AGES_ERR_OUT_OF_MEMORY;
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, level);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_contentSizeFlag, 1);
    const size_t n = ZSTD_compress2(cctx, out.data + out.size, bound, src, (size_t)size);
    ZSTD_freeCCtx(cctx);
    if (ZSTD_isError(n)) {
        return ZSTD_getErrorCode(n) == ZSTD_error_memory_allocation ? AGES_ERR_OUT_OF_MEMORY : AGES_ERR_INTERNAL;
    }
    out.size += n;
    return AGES_OK;
}

ages_result zdecompress(const ages_host_api* host, const void* src, uint64_t disk_size, uint64_t mem_size, Buf& out) {
    if (!host || !src) return AGES_ERR_INVALID_ARG;
    if (disk_size == 0 || disk_size > AGES_REPLAY_MAX_CHUNK_BYTES || mem_size > AGES_REPLAY_MAX_CHUNK_BYTES ||
        mem_size > disk_size * AGES_REPLAY_MAX_ZSTD_RATIO)
        return AGES_ERR_CORRUPT_DATA;

    // Exactly one frame, whose declared content size and window are within limits. The one-shot
    // decoder does not enforce ZSTD_d_windowLogMax, so the header is checked here.
    ZSTD_frameHeader fh;
    if (ZSTD_getFrameHeader(&fh, src, (size_t)disk_size) != 0) return AGES_ERR_CORRUPT_DATA;
    if (fh.frameType != ZSTD_frame || fh.dictID != 0 || fh.frameContentSize != mem_size ||
        fh.windowSize > (1ull << kWindowLogMax))
        return AGES_ERR_CORRUPT_DATA;
    const size_t frame = ZSTD_findFrameCompressedSize(src, (size_t)disk_size);
    if (ZSTD_isError(frame) || frame != disk_size) return AGES_ERR_CORRUPT_DATA;

    out.clear();
    if (!out.reserve(mem_size ? mem_size : 1)) return AGES_ERR_OUT_OF_MEMORY;
    ZSTD_DCtx* dctx = ZSTD_createDCtx_advanced(custom_mem(host));
    if (!dctx) return AGES_ERR_OUT_OF_MEMORY;
    ZSTD_DCtx_setParameter(dctx, ZSTD_d_windowLogMax, (int)kWindowLogMax);
    const size_t n = ZSTD_decompressDCtx(dctx, out.data, (size_t)mem_size, src, (size_t)disk_size);
    ZSTD_freeDCtx(dctx);
    if (ZSTD_isError(n)) return map_error(n);
    if (n != mem_size) return AGES_ERR_CORRUPT_DATA;
    out.size = mem_size;
    return AGES_OK;
}

} // namespace replay
} // namespace ages
