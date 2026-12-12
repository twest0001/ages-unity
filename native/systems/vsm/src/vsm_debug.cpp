// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// debug_dump: the state as text, for editor tools.
#include <stdarg.h>
#include <stdio.h>

#include "src/vsm_context.h"

namespace ages {
namespace vsm {

namespace {

constexpr uint32_t kMaxCasterLines = 256;

struct Text {
    const ages_writer* out;
    ages_result result;

    __attribute__((format(printf, 2, 3))) void line(const char* fmt, ...)
    {
        if (result != AGES_OK) return;
        char buffer[256];
        va_list args;
        va_start(args, fmt);
        int n = vsnprintf(buffer, sizeof buffer - 1, fmt, args);
        va_end(args);
        if (n < 0) return;
        if (n > static_cast<int>(sizeof buffer) - 2) n = static_cast<int>(sizeof buffer) - 2;
        buffer[n++] = '\n';
        result = out->write(out->user, buffer, static_cast<uint64_t>(n));
    }
};

const char* type_name(int32_t type)
{
    if (type == AGES_VSM_LIGHT_DIRECTIONAL) return "directional";
    return type == AGES_VSM_LIGHT_POINT ? "point" : "spot";
}

}  // namespace

ages_result AGES_CALL debug_dump(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    Text t = {out, AGES_OK};
    t.line("vsm frame %u: %u lights, %u views, %u casters, %u cache entries, resolution bias %.3f", ctx->frame_number,
           ctx->light_pool.size(), ctx->view_pool.size(), ctx->caster_pool.size(), ctx->entries.size(),
           static_cast<double>(ctx->dynres.bias));
    t.line("pool %ux%u x%u, page table %ux%u, generation %u", ctx->resources.pool_width, ctx->resources.pool_height,
           ctx->resources.pool_slices, ctx->resources.page_table_width, ctx->resources.page_table_height,
           ctx->resources.generation);
    for (uint32_t i = 0; i < ctx->light_pool.size(); ++i) {
        const uint32_t slot = ctx->light_pool.index_at(i);
        const Light& l = ctx->lights[slot];
        t.line("light %u %s radius %g mobility %.2f", slot, type_name(l.desc.type),
               static_cast<double>(l.desc.radius), static_cast<double>(l.mobility));
    }
    for (uint32_t i = 0; i < ctx->entries.size(); ++i) {
        const CacheEntry* e = ctx->entries[i];
        t.line("entry light %u view %d maps %u id %d prev %d rendered %d%s%s%s",
               HandlePool::index(e->light), e->view ? static_cast<int>(HandlePool::index(e->view)) : -1, e->map_count,
               e->vsm_id, e->prev_vsm_id, e->rendered_frame, e->uncached ? " uncached" : "",
               e->key_distant ? " distant" : "", e->referenced ? "" : " unreferenced");
    }
    uint32_t dynamic = 0;
    for (uint32_t i = 0; i < ctx->caster_pool.size(); ++i)
        if (ctx->casters[ctx->caster_pool.index_at(i)].dynamic) ++dynamic;
    t.line("dynamic casters %u", dynamic);
    for (uint32_t i = 0; i < ctx->caster_pool.size() && i < kMaxCasterLines; ++i) {
        const uint32_t slot = ctx->caster_pool.index_at(i);
        const Caster& c = ctx->casters[slot];
        t.line("caster %u instances %u+%u flags %u mode %d %s pending %u last %u", slot, c.desc.first_instance,
               c.desc.instance_count, c.desc.flags, c.desc.invalidation_mode, c.dynamic ? "dynamic" : "static",
               c.pending, c.last_invalidated);
    }
    return t.result;
}

}  // namespace vsm
}  // namespace ages
