// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Test-only images of the stream library whose state format is incompatible with
// the real one, for tests/swap/swap_refusal.cpp. Never installed into a package.
//
// The library's own objects are built with AGES_STATIC_PLUGINS, so its entry point
// is ages_plugin_get_stream; this file exports ages_plugin_get with a changed copy
// of the descriptor:
//   AGES_STREAM_VARIANT_SCHEMA2     writes and reads state schema 2 only (min 2):
//                                   the loader must refuse it at preflight.
//   AGES_STREAM_VARIANT_STRICTLOAD  claims to read schemas 1..2 but its reader
//                                   understands only schema 2 blobs, as if a format
//                                   change forgot to bump state_schema_min: the
//                                   real reader is handed a schema 2 header and
//                                   must refuse it at the load-state stage.
#include <stdlib.h>
#include <string.h>

#include "ages/ages_plugin.h"
#include "ages/ages_stream.h"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get_stream(uint32_t host_abi_major);

namespace {

ages_plugin_desc g_desc;
const ages_plugin_desc* g_inner;

#if defined(AGES_STREAM_VARIANT_STRICTLOAD)
ages_result AGES_CALL strict_state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!blob || size < sizeof(ages_state_header)) return AGES_ERR_CORRUPT_DATA;
    void* copy = malloc(size_t(size));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob, size_t(size));
    ages_state_header header;
    memcpy(&header, copy, sizeof header);
    header.schema = 2;
    memcpy(copy, &header, sizeof header);
    const ages_result r = g_inner->state_load(ctx, copy, size);
    free(copy);
    return r;
}
#endif

}  // namespace

AGES_PLUGIN_ENTRY(stream)
{
    g_inner = ages_plugin_get_stream(host_abi_major);
    if (!g_inner) return nullptr;
    g_desc = *g_inner;
#if defined(AGES_STREAM_VARIANT_SCHEMA2)
    g_desc.state_schema = 2;
    g_desc.state_schema_min = 2;
#elif defined(AGES_STREAM_VARIANT_STRICTLOAD)
    g_desc.state_schema = 2;
    g_desc.state_schema_min = 1;
    g_desc.state_load = strict_state_load;
#else
#error "define AGES_STREAM_VARIANT_SCHEMA2 or AGES_STREAM_VARIANT_STRICTLOAD"
#endif
    return &g_desc;
}
