// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Linking: a sequence and everything it nests become one flat section list and
// a fixed output slot table (docs/systems/cine/tracks/COMMON.md rules 2 and 3).
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

struct Builder {
    ages_plugin_ctx* ctx;
    Linked* linked;
    const Asset* stack[AGES_CINE_MAX_DEPTH + 1];
    uint32_t depth = 0;
};

const Asset* find_by_hash(const ages_plugin_ctx* ctx, uint64_t hash)
{
    for (const Asset* a : ctx->assets)
        if (a->content_hash == hash) return a;
    return nullptr;
}

bool is_event_track(int32_t type)
{
    return type == AGES_CINE_TRACK_EVENT || type == AGES_CINE_TRACK_AUDIO_TRIGGER;
}

// `map` turns this asset's binding indices into linked ones.
ages_result flatten(Builder& b, const Asset* asset, const Array<int32_t>& map, int32_t level, int32_t bias)
{
    const AssetView& v = asset->view;
    for (uint32_t t = 0; t < v.count(kTracks); ++t) {
        const ages_cine_track_desc& track = v.tracks[t];
        if (track.flags & AGES_CINE_TRACK_MUTED) continue;
        for (uint32_t i = 0; i < track.section_count; ++i) {
            const uint32_t si = track.first_section + i;
            const ages_cine_section_desc& s = v.sections[si];
            if (s.flags & AGES_CINE_SECTION_INACTIVE) continue;

            if (track.type != AGES_CINE_TRACK_SEQUENCE) {
                if (b.linked->sections.size() >= AGES_CINE_MAX_SECTIONS) return AGES_ERR_UNSUPPORTED;
                FlatSection f = {};
                f.asset = asset;
                f.track = t;
                f.section = si;
                f.level = level;
                f.slot = -1;
                f.binding = track.binding < 0 ? -1 : map[uint32_t(track.binding)];
                f.camera = track.type == AGES_CINE_TRACK_CAMERA_CUT ? map[uint32_t(s.payload)] : -1;
                f.bias = bias;
                if (!b.linked->sections.push(f)) return AGES_ERR_OUT_OF_MEMORY;
                continue;
            }

            const ages_cine_sub_desc& sub = v.subs[s.payload];
            const Asset* child = find_by_hash(b.ctx, sub.content_hash);
            if (!child) return AGES_CINE_ERR_UNLINKED;
            for (uint32_t d = 0; d < b.depth; ++d)
                if (b.stack[d] == child) return AGES_CINE_ERR_CYCLE;
            if (b.depth >= AGES_CINE_MAX_DEPTH) return AGES_CINE_ERR_CYCLE;
            if (b.linked->levels.size() >= AGES_CINE_MAX_SECTIONS) return AGES_ERR_UNSUPPORTED;

            const BlobHead& outer = *v.head;
            const BlobHead& inner = *child->view.head;
            Level l = {};
            l.transform.outer_start = (s.flags & AGES_CINE_SECTION_NO_START) ? outer.start_tick : s.start_tick;
            l.transform.scale = double(sub.play_rate) * ticks_per_second(inner.tick_rate) /
                                ticks_per_second(outer.tick_rate);
            l.transform.start_offset = sub.start_offset_ticks;
            l.transform.first_loop_offset = (sub.flags & AGES_CINE_SUB_LOOP) ? sub.first_loop_offset_ticks : 0;
            l.transform.inner_start = inner.start_tick;
            l.transform.inner_end = double(inner.end_tick) - sub.end_offset_ticks;
            l.transform.loop = (sub.flags & AGES_CINE_SUB_LOOP) != 0;
            l.outer = asset;
            l.section = si;
            l.track = t;
            l.parent = level;
            l.depth = b.depth;  // the root is depth 0 on the stack
            const int32_t child_level = int32_t(b.linked->levels.size());
            if (!b.linked->levels.push(l)) return AGES_ERR_OUT_OF_MEMORY;

            // Overridden inner bindings reuse an outer one; the rest are appended.
            const uint32_t n = child->view.count(kBindings);
            Array<int32_t> child_map(b.ctx->host, AGES_MEM_TEMP);
            if (!child_map.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t k = 0; k < n; ++k) child_map[k] = -1;
            for (uint32_t o = 0; o < sub.override_count; ++o) {
                const ages_cine_override_desc& ov = v.overrides[sub.first_override + o];
                if (uint32_t(ov.inner_binding) < n) child_map[uint32_t(ov.inner_binding)] = map[uint32_t(ov.outer_binding)];
            }
            for (uint32_t k = 0; k < n; ++k) {
                if (child_map[k] >= 0) continue;
                ages_cine_binding_desc binding = child->view.bindings[k];
                // Parents come first, so the parent is already mapped.
                if (binding.parent >= 0) binding.parent = child_map[uint32_t(binding.parent)];
                child_map[k] = int32_t(b.linked->bindings.size());
                if (!b.linked->bindings.push(binding)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (!b.linked->deps.push(child)) return AGES_ERR_OUT_OF_MEMORY;

            b.stack[b.depth++] = child;
            const ages_result r = flatten(b, child, child_map, child_level, bias + sub.bias);
            --b.depth;
            if (r != AGES_OK) return r;
        }
    }
    return AGES_OK;
}

// The slot a flat section writes. False for event and trigger sections.
bool slot_of(const FlatSection& f, ages_cine_slot_desc* out)
{
    const ages_cine_track_desc& t = f.track_desc();
    if (is_event_track(t.type)) return false;
    ages_cine_slot_desc s = {};
    s.binding = f.binding;
    s.property_id = t.property_id;
    s.kind = AGES_CINE_SLOT_VALUE;
    s.track_type = t.type;
    s.component_count = 1;
    s.sample_offset = -1;
    const char* fallback = nullptr;
    switch (t.type) {
    case AGES_CINE_TRACK_TRANSFORM: s.component_count = 9; fallback = "transform"; break;
    case AGES_CINE_TRACK_VECTOR: s.component_count = f.section_desc().channel_count; break;
    case AGES_CINE_TRACK_COLOR: s.component_count = 4; break;
    case AGES_CINE_TRACK_VISIBILITY: fallback = "visibility"; break;
    case AGES_CINE_TRACK_ACTIVATION: fallback = "activation"; break;
    case AGES_CINE_TRACK_FADE: s.binding = -1; fallback = "fade"; break;
    case AGES_CINE_TRACK_TIME_DILATION: s.binding = -1; fallback = "time_dilation"; break;
    case AGES_CINE_TRACK_ANIMATION: s.kind = AGES_CINE_SLOT_ANIMATION; s.component_count = 0; break;
    case AGES_CINE_TRACK_AUDIO: s.kind = AGES_CINE_SLOT_AUDIO; s.component_count = 0; break;
    case AGES_CINE_TRACK_CAMERA_CUT: s.kind = AGES_CINE_SLOT_CAMERA_CUT; s.component_count = 0; s.binding = -1; break;
    default: break;
    }
    if (!s.property_id && fallback) s.property_id = ages_name_id(fallback);
    *out = s;
    return true;
}

uint64_t slot_key(const ages_cine_slot_desc& s)
{
    return (uint64_t(s.binding + 1) << 40) | (uint64_t(s.kind) << 32) | s.property_id;
}

bool slot_less(const ages_cine_slot_desc& a, const ages_cine_slot_desc& b)
{
    if (a.binding != b.binding) return a.binding < b.binding;
    if (a.kind != b.kind) return a.kind < b.kind;
    return a.property_id < b.property_id;
}

ages_result build_slots(Builder& b)
{
    Linked& l = *b.linked;
    HashMap64 index(b.ctx->host);
    ages_cine_slot_desc s;
    for (const FlatSection& f : l.sections) {
        if (!slot_of(f, &s)) continue;
        uint32_t at = 0;
        if (index.find(slot_key(s), &at)) {
            if (l.slots[at].component_count != s.component_count) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (l.slots.size() >= AGES_CINE_MAX_SLOTS) return AGES_ERR_UNSUPPORTED;
        if (!index.set(slot_key(s), l.slots.size()) || !l.slots.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 1; i < l.slots.size(); ++i) {
        const ages_cine_slot_desc key = l.slots[i];
        uint32_t j = i;
        for (; j > 0 && slot_less(key, l.slots[j - 1]); --j) l.slots[j] = l.slots[j - 1];
        l.slots[j] = key;
    }
    for (uint32_t i = 0; i < l.slots.size(); ++i) {
        ages_cine_slot_desc& slot = l.slots[i];
        if (!index.set(slot_key(slot), i)) return AGES_ERR_OUT_OF_MEMORY;
        slot.value_offset = l.value_count;
        l.value_count += slot.component_count;
        if (slot.kind != AGES_CINE_SLOT_VALUE) {
            slot.sample_offset = int32_t(l.sample_count);
            l.sample_count += slot.kind == AGES_CINE_SLOT_CAMERA_CUT ? 2u : AGES_CINE_MAX_SAMPLES;
        }
    }

    if (!l.ranges.resize(l.slots.size())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t total = 0;
    for (uint32_t i = 0; i < l.sections.size(); ++i) {
        FlatSection& f = l.sections[i];
        if (!slot_of(f, &s)) {
            if (!l.event_sections.push(i)) return AGES_ERR_OUT_OF_MEMORY;
            continue;
        }
        uint32_t at = 0;
        index.find(slot_key(s), &at);
        f.slot = int32_t(at);
        ++l.ranges[at].count;
        ++total;
    }
    if (!l.slot_sections.resize(total)) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t first = 0;
    for (uint32_t i = 0; i < l.ranges.size(); ++i) {
        l.ranges[i].first = first;
        first += l.ranges[i].count;
        l.ranges[i].count = 0;
    }
    for (uint32_t i = 0; i < l.sections.size(); ++i) {
        const int32_t slot = l.sections[i].slot;
        if (slot < 0) continue;
        SlotRange& r = l.ranges[uint32_t(slot)];
        // Insert by (layer order, flat index): COMMON rule 9.
        const int32_t order = l.sections[i].track_desc().order;
        uint32_t j = r.first + r.count++;
        for (; j > r.first && l.sections[l.slot_sections[j - 1]].track_desc().order > order; --j)
            l.slot_sections[j] = l.slot_sections[j - 1];
        l.slot_sections[j] = i;
    }
    return AGES_OK;
}

}  // namespace

ages_result ensure_linked(ages_plugin_ctx* ctx, Asset* asset)
{
    if (asset->linked) return AGES_OK;
    Linked* linked = ctx->host.create<Linked>(ctx->host);
    if (!linked) return AGES_ERR_OUT_OF_MEMORY;
    Builder b = {};
    b.ctx = ctx;
    b.linked = linked;
    b.stack[0] = asset;
    b.depth = 1;

    const uint32_t n = asset->view.count(kBindings);
    Array<int32_t> map(ctx->host, AGES_MEM_TEMP);
    ages_result r = map.resize(n) && linked->bindings.append(asset->view.bindings, n) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK) {
        for (uint32_t i = 0; i < n; ++i) map[i] = int32_t(i);
        r = flatten(b, asset, map, -1, 0);
    }
    if (r == AGES_OK) r = build_slots(b);
    if (r != AGES_OK) {
        ctx->host.destroy(linked);
        return r;
    }
    asset->linked = linked;
    return AGES_OK;
}

void drop_link(ages_plugin_ctx* ctx, Asset* asset)
{
    if (!asset->linked) return;
    ctx->host.destroy(asset->linked);
    asset->linked = nullptr;
}

ages_result asset_info(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_asset_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != 1u) return AGES_ERR_VERSION;
    Asset* asset = find_asset(ctx, id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    const ages_result r = ensure_linked(ctx, asset);
    if (r != AGES_OK && r != AGES_CINE_ERR_UNLINKED) return r;
    const BlobHead& h = *asset->view.head;
    ages_cine_asset_info info = {};
    info.size = sizeof(info);
    info.version = 1u;
    info.content_hash = asset->content_hash;
    info.tick_rate = h.tick_rate;
    info.display_rate = h.display_rate;
    info.start_tick = h.start_tick;
    info.end_tick = h.end_tick;
    if (const Linked* l = asset->linked) {
        info.slot_count = l->slots.size();
        info.value_count = l->value_count;
        info.sample_count = l->sample_count;
        info.section_count = l->sections.size();
        info.binding_count = l->bindings.size();
        info.linked = 1;
    }
    *out = info;
    return AGES_OK;
}

namespace {
template <class T>
ages_result copy_list(const Array<T>& from, T* out, uint32_t capacity, uint32_t* out_count)
{
    *out_count = from.size();
    if (from.size() > capacity || (from.size() && !out)) return AGES_ERR_BUFFER_TOO_SMALL;
    if (from.size()) memcpy(out, from.data(), size_t(from.size()) * sizeof(T));
    return AGES_OK;
}
}  // namespace

ages_result asset_slots(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_slot_desc* out, uint32_t capacity,
                        uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    Asset* asset = find_asset(ctx, id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    const ages_result r = ensure_linked(ctx, asset);
    return r != AGES_OK ? r : copy_list(asset->linked->slots, out, capacity, out_count);
}

ages_result asset_bindings(ages_plugin_ctx* ctx, ages_asset_id id, ages_cine_binding_desc* out, uint32_t capacity,
                           uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    Asset* asset = find_asset(ctx, id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    const ages_result r = ensure_linked(ctx, asset);
    return r != AGES_OK ? r : copy_list(asset->linked->bindings, out, capacity, out_count);
}

}  // namespace cine
}  // namespace ages
