// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Validation of dialogue asset blobs (layout in ages/ages_dialog.h). Blobs are
// untrusted: every count, range, index and enum is checked before use.

#include <stdint.h>
#include <string.h>

#include "src/dialog_internal.hpp"

namespace ages {
namespace dialog {
namespace {

bool in_range(uint32_t begin, uint32_t count, uint32_t total) { return begin <= total && count <= total - begin; }

bool var_type_ok(int32_t type) { return type == AGES_DIALOG_TYPE_F32 || type == AGES_DIALOG_TYPE_I32; }

const char* check_tables(const AssetView& v)
{
    const ages_dialog_asset_header& h = *v.header;

    for (uint32_t i = 0; i < h.link_count; ++i)
        if (v.links[i] >= h.node_count) return "link target out of range";

    for (uint32_t i = 0; i < h.var_count; ++i) {
        if (v.vars[i].name_id == 0 || !var_type_ok(v.vars[i].type)) return "bad variable";
        for (uint32_t j = 0; j < i; ++j)
            if (v.vars[j].name_id == v.vars[i].name_id) return "duplicate variable name";
    }
    for (uint32_t i = 0; i < h.requirement_count; ++i) {
        const ages_dialog_requirement_def& r = v.requirements[i];
        if (r.var >= h.var_count || r.op < AGES_DIALOG_OP_LT || r.op > AGES_DIALOG_OP_GT
            || (r.on_fail != AGES_DIALOG_REQ_FAILED_VISIBLE && r.on_fail != AGES_DIALOG_REQ_FAILED_HIDDEN))
            return "bad requirement";
    }
    for (uint32_t i = 0; i < h.effect_count; ++i) {
        const ages_dialog_effect_def& e = v.effects[i];
        if (e.kind < AGES_DIALOG_EFFECT_SET || e.kind > AGES_DIALOG_EFFECT_HOST || e._pad0 != 0) return "bad effect";
        if (e.kind != AGES_DIALOG_EFFECT_HOST && e.target >= h.var_count) return "effect variable out of range";
    }
    for (uint32_t i = 0; i < h.choice_count; ++i) {
        const uint32_t var = v.choices[i].repeat_var;
        if (var == AGES_DIALOG_NONE) continue;
        if (var >= h.var_count || v.vars[var].type != AGES_DIALOG_TYPE_I32) return "bad repeat variable";
    }
    for (uint32_t i = 0; i < h.node_count; ++i) {
        const ages_dialog_node_def& n = v.nodes[i];
        if (n.id == 0 || (i > 0 && n.id <= v.nodes[i - 1].id)) return "node ids not ascending";
        if (n.kind < AGES_DIALOG_NODE_LINE || n.kind > AGES_DIALOG_NODE_END) return "unknown node kind";
        if ((n.flags & ~AGES_DIALOG_NODE_IGNORE_REQUIREMENTS_ON_ADVANCE) != 0) return "unknown node flags";
        if (n.branch_order < AGES_DIALOG_ORDER_RANDOM || n.branch_order > AGES_DIALOG_ORDER_LAST)
            return "unknown branch order";
        if (!in_range(n.link_begin, n.link_count, h.link_count)
            || !in_range(n.requirement_begin, n.requirement_count, h.requirement_count)
            || !in_range(n.effect_begin, n.effect_count, h.effect_count)
            || !in_range(n.choice_begin, n.choice_count, h.choice_count))
            return "node range out of its table";
        if (n.effect_count > AGES_DIALOG_MAX_NODE_EFFECTS) return "too many effects on a node";
        if (n.kind == AGES_DIALOG_NODE_LINK && n.link_entry_id == 0) return "link node without an entry";
        if (n.kind == AGES_DIALOG_NODE_END && n.effect_count != 0) return "effects on an end node";
        if (n._pad0 != 0) return "nonzero pad";
    }
    for (uint32_t i = 0; i < h.entry_count; ++i) {
        const ages_dialog_entry_def& e = v.entries[i];
        if (e.entry_id == 0 || !in_range(e.link_begin, e.link_count, h.link_count)) return "bad entry point";
        for (uint32_t j = 0; j < i; ++j)
            if (v.entries[j].entry_id == e.entry_id && v.entries[j].identifier_id == e.identifier_id)
                return "duplicate entry point";
    }
    return nullptr;
}

}  // namespace

ages_result asset_parse(const void* data, uint64_t size, AssetView* out, const char** why)
{
    const auto fail = [why](const char* reason, ages_result r = AGES_ERR_CORRUPT_DATA) {
        *why = reason;
        return r;
    };
    if (!data || (reinterpret_cast<uintptr_t>(data) & 3u) != 0) return fail("null or unaligned blob");
    if (size < sizeof(ages_dialog_asset_header)) return fail("shorter than the header");
    const ages_dialog_asset_header* h = static_cast<const ages_dialog_asset_header*>(data);
    if (h->magic != AGES_DIALOG_ASSET_MAGIC) return fail("not a dialogue asset");
    if (h->version != AGES_DIALOG_ASSET_VERSION) return fail("unsupported asset version", AGES_ERR_VERSION);
    if (h->header_size != sizeof(*h) || h->flags != 0) return fail("bad header");
    if (h->node_count == 0 || h->node_count > AGES_DIALOG_MAX_NODES || h->link_count > AGES_DIALOG_MAX_NODES
        || h->requirement_count > AGES_DIALOG_MAX_NODES || h->effect_count > AGES_DIALOG_MAX_NODES
        || h->choice_count > AGES_DIALOG_MAX_NODES || h->var_count > AGES_DIALOG_MAX_VARS
        || h->entry_count > AGES_DIALOG_MAX_ENTRIES)
        return fail("count over its limit");

    // The counts are bounded above, so these sums cannot overflow.
    const uint64_t sizes[] = {
        uint64_t(h->node_count) * sizeof(ages_dialog_node_def),
        uint64_t(h->link_count) * sizeof(uint32_t),
        uint64_t(h->requirement_count) * sizeof(ages_dialog_requirement_def),
        uint64_t(h->effect_count) * sizeof(ages_dialog_effect_def),
        uint64_t(h->choice_count) * sizeof(ages_dialog_choice_def),
        uint64_t(h->var_count) * sizeof(ages_dialog_var_def),
        uint64_t(h->entry_count) * sizeof(ages_dialog_entry_def),
    };
    uint64_t total = sizeof(*h);
    for (const uint64_t s : sizes) total += s;
    if (total != size || h->total_size != total) return fail("size does not match the counts");

    const uint8_t* p = static_cast<const uint8_t*>(data) + sizeof(*h);
    AssetView v = {};
    v.header = h;
    v.nodes = reinterpret_cast<const ages_dialog_node_def*>(p);
    p += sizes[0];
    v.links = reinterpret_cast<const uint32_t*>(p);
    p += sizes[1];
    v.requirements = reinterpret_cast<const ages_dialog_requirement_def*>(p);
    p += sizes[2];
    v.effects = reinterpret_cast<const ages_dialog_effect_def*>(p);
    p += sizes[3];
    v.choices = reinterpret_cast<const ages_dialog_choice_def*>(p);
    p += sizes[4];
    v.vars = reinterpret_cast<const ages_dialog_var_def*>(p);
    p += sizes[5];
    v.entries = reinterpret_cast<const ages_dialog_entry_def*>(p);

    if (const char* reason = check_tables(v)) return fail(reason);
    *out = v;
    *why = "";
    return AGES_OK;
}

}  // namespace dialog
}  // namespace ages
