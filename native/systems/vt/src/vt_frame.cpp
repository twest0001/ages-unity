// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One update (DESIGN section 5.1): residency, page production, page-table
// writes, shader constants, and the pages the engine could not render.
#include "vt_internal.hpp"

namespace ages {
namespace vt {
namespace {

bool check_output(const ages_vt_frame_output* o)
{
    return o && o->size >= sizeof(ages_vt_frame_output) && (o->pages || !o->page_capacity) &&
           (o->writes || !o->write_capacity) && (o->ranges || !o->range_capacity) &&
           (o->constants || !o->constant_capacity);
}

void residency(Context* c, uint32_t frame)
{
    const uint32_t threshold = c->quality.page_free_threshold;
    const uint32_t since = frame > threshold ? frame - threshold : 0u;
    for (uint32_t i = 0; i < AGES_VT_MAX_POOLS; ++i) {
        Pool& p = c->pools[i];
        if (!p.pages) continue;
        ages_vt_epic_residency(&p.mip_bias, &p.last_oversubscribed, frame, ages_vt_epic_pool_num_slots(p.pages),
                               ages_vt_epic_pool_num_locked(p.pages), ages_vt_epic_pool_num_visible(p.pages, since),
                               &c->quality);
    }
}

void write_page(const Context* c, const ages_vt_epic_produced& in, uint32_t index, ages_vt_page* out)
{
    const Texture& t = c->textures[in.table_id];
    const ages_vt_epic_texture& e = c->table[in.table_id];
    const Pool& p = c->pools[HandlePool::index(t.pool_id)];
    memset(out, 0, sizeof(*out));
    ages_vt_epic_page_view(&t.desc, &p.desc, in.vaddress, in.level, out);
    out->id = (uint64_t(c->serial) << 32) | index;
    out->texture.id = c->texture_ids.id_of_index(in.table_id);
    out->pool.id = t.pool_id;
    out->dest_x = in.slot % e.pool_width;
    out->dest_y = in.slot / e.pool_width;
    out->priority = in.priority;
    out->flags = in.flags | ((e.flags & AGES_VT_TEXTURE_CLEAR) ? AGES_VT_PAGE_CLEAR : 0u);
    out->table_id = in.table_id;
}

// Page-table writes of every texture, as far as the arrays reach.
void drain_tables(Context* c, ages_vt_frame_output* out)
{
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t) {
        const ages_vt_epic_texture& e = c->table[t];
        if (!e.map) continue;
        if (out->range_capacity - out->range_count < e.max_level + 1u) {
            out->flags |= AGES_VT_OUT_MORE_PENDING;
            continue;
        }
        uint32_t mip_count[AGES_VT_MAX_LEVELS];
        int more = 0;
        uint32_t first = out->write_count;
        out->write_count += ages_vt_epic_map_drain(e.map, out->writes ? out->writes + first : nullptr,
                                                   out->write_capacity - first, mip_count, &more);
        for (uint32_t mip = 0; mip <= e.max_level; ++mip) {
            if (!mip_count[mip]) continue;
            ages_vt_table_range& r = out->ranges[out->range_count++];
            memset(&r, 0, sizeof(r));
            r.texture.id = c->texture_ids.id_of_index(t);
            r.mip = mip;
            r.first = first;
            r.count = mip_count[mip];
            first += mip_count[mip];
        }
        if (more)
            out->flags |= AGES_VT_OUT_MORE_PENDING;
        else
            c->textures[t].table_ready = 1;
    }
}

void write_constants(Context* c, const double render_origin[3], ages_vt_frame_output* out)
{
    uint32_t count = 0;
    for (uint32_t t = 0; t < AGES_VT_MAX_TEXTURES; ++t)
        if (c->table[t].map) count = t + 1u;
    out->constant_count = count;
    for (uint32_t t = 0; t < count; ++t) {
        const ages_vt_epic_texture& e = c->table[t];
        if (!e.map) {
            memset(&out->constants[t], 0, sizeof(out->constants[t]));
            continue;
        }
        const Pool& p = c->pools[HandlePool::index(c->textures[t].pool_id)];
        ages_vt_epic_constants(&c->textures[t].desc, &p.desc, t, e.max_level, p.mip_bias + c->quality.mip_bias,
                               c->quality.max_anisotropy, e.root_mapped && c->textures[t].table_ready,
                               render_origin, &out->constants[t]);
    }
}

}  // namespace

ages_result AGES_CALL update(ages_plugin_ctx* ctx, ages_vt vt, const ages_vt_frame_input* input,
                             ages_vt_frame_output* output)
{
    if (!ctx || !input || input->size < sizeof(ages_vt_frame_input) || !check_output(output))
        return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (input->version != AGES_VT_FRAME_INPUT_VERSION || output->version != AGES_VT_FRAME_OUTPUT_VERSION)
        return AGES_ERR_VERSION;
    if (c->updated && input->frame < c->frame) return AGES_ERR_INVALID_ARG;
    for (int i = 0; i < 3; ++i)
        if (!__builtin_isfinite(input->render_origin[i])) return AGES_ERR_INVALID_ARG;
    for (uint32_t t = output->constant_capacity; t < AGES_VT_MAX_TEXTURES; ++t)
        if (c->table[t].map) return AGES_ERR_BUFFER_TOO_SMALL;

    const uint32_t capacity = output->page_capacity < kMaxPagesPerUpdate ? output->page_capacity
                                                                         : kMaxPagesPerUpdate;
    if (!c->last_pages.resize(capacity)) return AGES_ERR_OUT_OF_MEMORY;

    const uint32_t frame = uint32_t(input->frame);
    c->frame = input->frame;
    c->updated = 1;
    ++c->serial;

    output->page_count = output->write_count = output->range_count = output->constant_count = 0;
    output->flags = c->full_refresh ? AGES_VT_OUT_FULL_REFRESH : 0u;
    c->full_refresh = 0;

    residency(c, frame);
    ages_vt_epic_stats stats;
    const uint32_t produced = ages_vt_epic_update(c->requests, c->table, &c->quality, frame, input->flags,
                                                  c->last_pages.data(), capacity, &stats);
    c->last_pages.resize(produced);   // shrinking keeps the storage
    for (uint32_t i = 0; i < produced; ++i) write_page(c, c->last_pages[i], i, &output->pages[i]);
    output->page_count = produced;

    drain_tables(c, output);
    write_constants(c, input->render_origin, output);

    output->requested_pages = stats.requested;
    output->resident_pages = stats.resident;
    output->produced_pages = stats.produced;
    output->throttled_pages = stats.throttled;
    output->failed_pages = stats.failed;
    output->invalid_words = c->invalid_words;
    output->_pad0 = 0;
    c->invalid_words = 0;
    return AGES_OK;
}

ages_result AGES_CALL pages_discard(ages_plugin_ctx* ctx, ages_vt vt, const uint64_t* page_ids, uint32_t count)
{
    if (!ctx || (count && !page_ids)) return AGES_ERR_INVALID_ARG;
    Context* c = ctx->context(vt);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t serial = uint32_t(page_ids[i] >> 32), index = uint32_t(page_ids[i]);
        if (serial != c->serial || index >= c->last_pages.size()) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const ages_vt_epic_produced& page = c->last_pages[index];
        ages_vt_epic_texture& e = c->table[page.table_id];
        if (!e.map) continue;   // destroyed since the update
        ages_vt_epic_slot s;
        ages_vt_epic_pool_get(e.pool, page.slot, &s);
        if (s.owner == page.table_id && s.vaddress == page.vaddress && s.level == page.level)
            ages_vt_epic_discard(&e, page.slot);
    }
    return result;
}

}  // namespace vt
}  // namespace ages
