// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Catalog registration: the blob is untrusted and every field is checked.
#include <string.h>

#include "uiflow_catalog.hpp"
#include "uiflow_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

bool finite_time(float v) { return v >= 0.0f && v <= 3600.0f; }  // false for NaN

bool parse(Catalog& c, const ages_cview& blob)
{
    const uint64_t size = blob.count;
    if (blob.stride != 1 || size < sizeof(ages_uiflow_catalog_header) || size > (1u << 24) || (size & 3u)) return false;
    if (!c.words.resize(uint32_t(size / 4))) return false;
    memcpy(c.words.data(), blob.data, size_t(size));
    const uint8_t* base = reinterpret_cast<const uint8_t*>(c.words.data());
    const auto* h = reinterpret_cast<const ages_uiflow_catalog_header*>(base);
    if (h->magic != AGES_UIFLOW_CATALOG_MAGIC || h->version != AGES_UIFLOW_CATALOG_VERSION ||
        h->header_size != sizeof(*h) || h->total_size != size || h->action_count > AGES_UIFLOW_MAX_ACTIONS)
        return false;
    // 64-bit sum: the 32-bit counts cannot overflow it.
    const uint64_t expected = sizeof(*h) + uint64_t(h->action_count) * sizeof(ages_uiflow_action_def) +
                              uint64_t(h->key_count) * sizeof(ages_uiflow_key_def) +
                              uint64_t(h->glyph_count) * sizeof(ages_uiflow_glyph_def) +
                              uint64_t(h->rule_count) * sizeof(ages_uiflow_family_rule);
    if (expected != size) return false;
    c.header = h;
    c.actions = reinterpret_cast<const ages_uiflow_action_def*>(base + sizeof(*h));
    c.keys = reinterpret_cast<const ages_uiflow_key_def*>(c.actions + h->action_count);
    c.glyphs = reinterpret_cast<const ages_uiflow_glyph_def*>(c.keys + h->key_count);
    c.rules = reinterpret_cast<const ages_uiflow_family_rule*>(c.glyphs + h->glyph_count);

    for (uint32_t i = 0; i < h->action_count; ++i) {
        const ages_uiflow_action_def& a = c.actions[i];
        if (!a.action_id || (i && a.action_id <= c.actions[i - 1].action_id) ||
            uint64_t(a.key_begin) + a.key_count > h->key_count)
            return false;
    }
    for (uint32_t i = 0; i < h->key_count; ++i) {
        const ages_uiflow_key_def& k = c.keys[i];
        if (!k.key_id || k.input_type < 0 || k.input_type >= AGES_UIFLOW_INPUT_COUNT || !finite_time(k.hold_time) ||
            !finite_time(k.rollback_time))
            return false;
    }
    return true;
}

uint32_t slot_of(const Context& ctx, uint64_t catalog_id)
{
    for (uint32_t i = 0; i < ctx.catalogs.size(); ++i)
        if (ctx.catalogs[i] && ctx.catalogs[i]->id == catalog_id) return i;
    return 0xFFFFFFFFu;
}

bool in_use(const Context& ctx, uint64_t catalog_id)
{
    for (uint32_t i = 0; i < ctx.players.size(); ++i)
        if (ctx.players[i] && ctx.players[i]->desc.catalog_id == catalog_id) return true;
    return false;
}

}  // namespace

const ages_uiflow_action_def* Catalog::action(uint32_t action_id) const
{
    uint32_t lo = 0, hi = header->action_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (actions[mid].action_id < action_id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < header->action_count && actions[lo].action_id == action_id ? &actions[lo] : nullptr;
}

uint32_t Catalog::glyph_of(uint32_t key_id, uint32_t family_id) const
{
    uint32_t fallback = 0;
    for (uint32_t i = 0; i < header->glyph_count; ++i) {
        if (glyphs[i].key_id != key_id) continue;
        if (glyphs[i].family_id == family_id) return glyphs[i].glyph_id;
        if (!glyphs[i].family_id) fallback = glyphs[i].glyph_id;
    }
    return fallback;
}

const Catalog* catalog_of(const Context& ctx, uint64_t catalog_id)
{
    const uint32_t at = catalog_id ? slot_of(ctx, catalog_id) : 0xFFFFFFFFu;
    return at == 0xFFFFFFFFu ? nullptr : ctx.catalogs[at];
}

bool catalog_exists(Context& ctx, uint64_t catalog_id)
{
    return catalog_of(ctx, catalog_id) != nullptr;
}

ages_result catalog_register(Context& ctx, uint64_t catalog_id, ages_cview blob)
{
    Catalog* next = ctx.host.create<Catalog>(ctx.host);
    if (!next) return AGES_ERR_OUT_OF_MEMORY;
    next->id = catalog_id;
    if (!parse(*next, blob)) {
        ctx.host.destroy(next);
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint32_t at = slot_of(ctx, catalog_id);
    if (at != 0xFFFFFFFFu) {
        ctx.host.destroy(ctx.catalogs[at]);
        ctx.catalogs[at] = next;
        // The keys under a running hold may have changed.
        for (uint32_t i = 0; i < ctx.players.size(); ++i) {
            Player* p = ctx.players[i];
            if (!p || p->desc.catalog_id != catalog_id) continue;
            holds_cancel_all(ctx, *p);
            p->bar_dirty = 1;
        }
        return AGES_OK;
    }
    for (uint32_t i = 0; i < ctx.catalogs.size(); ++i)
        if (!ctx.catalogs[i]) {
            ctx.catalogs[i] = next;
            return AGES_OK;
        }
    if (ctx.catalogs.size() >= AGES_UIFLOW_MAX_CATALOGS || !ctx.catalogs.push(next)) {
        ctx.host.destroy(next);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result catalog_unregister(Context& ctx, uint64_t catalog_id)
{
    const uint32_t at = slot_of(ctx, catalog_id);
    if (at == 0xFFFFFFFFu) return AGES_ERR_NOT_FOUND;
    if (in_use(ctx, catalog_id)) return AGES_ERR_STATE;
    ctx.host.destroy(ctx.catalogs[at]);
    ctx.catalogs[at] = nullptr;
    return AGES_OK;
}

void catalogs_destroy(Context& ctx)
{
    for (uint32_t i = 0; i < ctx.catalogs.size(); ++i)
        if (ctx.catalogs[i]) ctx.host.destroy(ctx.catalogs[i]);
    ctx.catalogs.clear();
}

}  // namespace uiflow
}  // namespace ages
