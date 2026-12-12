// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking, validating and registering sequence blobs. Blobs are untrusted: the
// cook and the register path run the same validation over the same view.
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

constexpr uint32_t kStride[kArrayCount] = {
    sizeof(ages_cine_binding_desc), sizeof(ages_cine_track_desc),  sizeof(ages_cine_section_desc),
    sizeof(ages_cine_channel_desc), sizeof(ages_cine_key),         sizeof(ages_cine_event_key),
    sizeof(ages_cine_clip_desc),    sizeof(ages_cine_sub_desc),    sizeof(ages_cine_override_desc),
};
// Per-array element caps keep every size computation far from overflow.
constexpr uint32_t kMaxCount[kArrayCount] = {4096, 16384, 65536, 262144, 1u << 22, 1u << 20, 16384, 4096, 16384};
constexpr uint64_t kHeadSize = sizeof(ages_asset_header) + sizeof(BlobHead);

uint64_t fnv1a64(const uint8_t* p, uint64_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

uint64_t blob_size_of(const uint32_t* count)
{
    uint64_t size = kHeadSize;
    for (uint32_t a = 0; a < kArrayCount; ++a) size += uint64_t(count[a]) * kStride[a];
    return size;
}

AssetView view_of(const uint8_t* blob)
{
    AssetView v = {};
    v.head = reinterpret_cast<const BlobHead*>(blob + sizeof(ages_asset_header));
    const uint8_t* at[kArrayCount];
    const uint8_t* p = blob + kHeadSize;
    for (uint32_t a = 0; a < kArrayCount; ++a) {
        at[a] = p;
        p += uint64_t(v.head->count[a]) * kStride[a];
    }
    v.bindings = reinterpret_cast<const ages_cine_binding_desc*>(at[kBindings]);
    v.tracks = reinterpret_cast<const ages_cine_track_desc*>(at[kTracks]);
    v.sections = reinterpret_cast<const ages_cine_section_desc*>(at[kSections]);
    v.channels = reinterpret_cast<const ages_cine_channel_desc*>(at[kChannels]);
    v.keys = reinterpret_cast<const ages_cine_key*>(at[kKeys]);
    v.event_keys = reinterpret_cast<const ages_cine_event_key*>(at[kEventKeys]);
    v.clips = reinterpret_cast<const ages_cine_clip_desc*>(at[kClips]);
    v.subs = reinterpret_cast<const ages_cine_sub_desc*>(at[kSubs]);
    v.overrides = reinterpret_cast<const ages_cine_override_desc*>(at[kOverrides]);
    return v;
}

bool rate_ok(ages_cine_rate r) { return r.num > 0 && r.den > 0; }
bool range_ok(uint32_t first, uint32_t count, uint32_t total) { return first <= total && count <= total - first; }
bool index_ok(int32_t i, uint32_t total) { return i >= 0 && uint32_t(i) < total; }

// Channels a section of this track type must have.
bool channel_count_ok(int32_t type, uint32_t n)
{
    switch (type) {
    case AGES_CINE_TRACK_TRANSFORM: return n == 9;
    case AGES_CINE_TRACK_VECTOR: return n >= 2 && n <= 4;
    case AGES_CINE_TRACK_COLOR: return n == 4;
    case AGES_CINE_TRACK_AUDIO: return n == 0 || n == 2;
    case AGES_CINE_TRACK_ACTIVATION:
    case AGES_CINE_TRACK_ANIMATION:
    case AGES_CINE_TRACK_CAMERA_CUT:
    case AGES_CINE_TRACK_SEQUENCE: return n == 0;
    default: return n == 1;
    }
}

bool channel_ok(const AssetView& v, const ages_cine_channel_desc& c)
{
    if (c.kind < AGES_CINE_CHANNEL_CURVE || c.kind > AGES_CINE_CHANNEL_TRIGGER) return false;
    if (c.pre_extrap < 0 || c.pre_extrap > AGES_CINE_EXTRAP_NONE) return false;
    if (c.post_extrap < 0 || c.post_extrap > AGES_CINE_EXTRAP_NONE) return false;
    if (!finite_d(c.default_value)) return false;
    const bool event = c.kind == AGES_CINE_CHANNEL_EVENT;
    if (!range_ok(c.first_key, c.key_count, v.count(event ? kEventKeys : kKeys))) return false;
    for (uint32_t i = 1; i < c.key_count; ++i) {
        const int32_t prev = event ? v.event_keys[c.first_key + i - 1].tick : v.keys[c.first_key + i - 1].tick;
        const int32_t tick = event ? v.event_keys[c.first_key + i].tick : v.keys[c.first_key + i].tick;
        // Events may share a tick; values may not.
        if (event ? tick < prev : tick <= prev) return false;
    }
    return true;
}

bool section_ok(const AssetView& v, const ages_cine_track_desc& t, const ages_cine_section_desc& s)
{
    const bool no_start = s.flags & AGES_CINE_SECTION_NO_START, no_end = s.flags & AGES_CINE_SECTION_NO_END;
    if (!no_start && !no_end && s.end_tick <= s.start_tick) return false;
    if (s.blend < AGES_CINE_BLEND_ABSOLUTE || s.blend > AGES_CINE_BLEND_OVERRIDE) return false;
    if (s.completion < AGES_CINE_COMPLETION_KEEP || s.completion > AGES_CINE_COMPLETION_RESTORE) return false;
    if (s.ease_in_ticks < 0 || s.ease_out_ticks < 0) return false;
    if (s.ease_in_curve < 0 || s.ease_in_curve >= AGES_CINE_EASE_COUNT) return false;
    if (s.ease_out_curve < 0 || s.ease_out_curve >= AGES_CINE_EASE_COUNT) return false;
    if (!channel_count_ok(t.type, s.channel_count) || !range_ok(s.first_channel, s.channel_count, v.count(kChannels)))
        return false;
    for (uint32_t i = 0; i < s.channel_count; ++i) {
        const int32_t kind = v.channels[s.first_channel + i].kind;
        if (t.type == AGES_CINE_TRACK_EVENT) {
            if (kind != AGES_CINE_CHANNEL_EVENT) return false;
        } else if (t.type == AGES_CINE_TRACK_AUDIO_TRIGGER) {
            if (kind != AGES_CINE_CHANNEL_TRIGGER) return false;
        } else if (kind != AGES_CINE_CHANNEL_CURVE && kind != AGES_CINE_CHANNEL_STEPPED) {
            return false;
        }
    }
    if (s.weight_channel != -1) {
        if (!index_ok(s.weight_channel, v.count(kChannels))) return false;
        if (v.channels[s.weight_channel].kind != AGES_CINE_CHANNEL_CURVE) return false;
    }
    switch (t.type) {
    case AGES_CINE_TRACK_ANIMATION:
    case AGES_CINE_TRACK_AUDIO: return index_ok(s.payload, v.count(kClips));
    case AGES_CINE_TRACK_SEQUENCE: return index_ok(s.payload, v.count(kSubs));
    case AGES_CINE_TRACK_CAMERA_CUT: return index_ok(s.payload, v.count(kBindings));
    default: return true;
    }
}

ages_result validate(const AssetView& v)
{
    const BlobHead& h = *v.head;
    if (!rate_ok(h.tick_rate) || !rate_ok(h.display_rate) || h.end_tick <= h.start_tick) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.count(kBindings); ++i) {
        const int32_t parent = v.bindings[i].parent;
        // A parent comes before its child, so the chain cannot loop.
        if (parent != -1 && (parent < 0 || uint32_t(parent) >= i)) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < v.count(kKeys); ++i) {
        const ages_cine_key& k = v.keys[i];
        if (!finite_d(k.value) || !finite_d(k.arrive_tangent) || !finite_d(k.leave_tangent) ||
            !finite_d(k.arrive_weight) || !finite_d(k.leave_weight))
            return AGES_ERR_CORRUPT_DATA;
        if ((k.flags & AGES_CINE_KEY_INTERP_MASK) > AGES_CINE_INTERP_CUBIC) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < v.count(kEventKeys); ++i)
        if (!finite_d(v.event_keys[i].payload_float)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.count(kChannels); ++i)
        if (!channel_ok(v, v.channels[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.count(kTracks); ++i) {
        const ages_cine_track_desc& t = v.tracks[i];
        if (t.type < 0 || t.type >= AGES_CINE_TRACK_COUNT) return AGES_ERR_CORRUPT_DATA;
        if (t.binding != -1 && !index_ok(t.binding, v.count(kBindings))) return AGES_ERR_CORRUPT_DATA;
        if (!range_ok(t.first_section, t.section_count, v.count(kSections))) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t s = 0; s < t.section_count; ++s)
            if (!section_ok(v, t, v.sections[t.first_section + s])) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < v.count(kClips); ++i) {
        const ages_cine_clip_desc& c = v.clips[i];
        if (!(c.play_rate > 0.0f) || !finite_d(c.play_rate)) return AGES_ERR_CORRUPT_DATA;
        if (!(c.duration_seconds > 0.0f) || !finite_d(c.duration_seconds)) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < v.count(kSubs); ++i) {
        const ages_cine_sub_desc& s = v.subs[i];
        if (!(s.play_rate > 0.0f) || !finite_d(s.play_rate)) return AGES_ERR_CORRUPT_DATA;
        if (!range_ok(s.first_override, s.override_count, v.count(kOverrides))) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t o = 0; o < s.override_count; ++o)
            if (!index_ok(v.overrides[s.first_override + o].outer_binding, v.count(kBindings)) ||
                v.overrides[s.first_override + o].inner_binding < 0)
                return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

uint32_t asset_lower_bound(const ages_plugin_ctx* ctx, ages_asset_id id)
{
    uint32_t lo = 0, hi = ctx->assets.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (ctx->assets[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

}  // namespace

ages_result sequence_cook(ages_plugin_ctx* ctx, const ages_cine_sequence_desc* desc, void* out, uint64_t capacity,
                          uint64_t* out_size)
{
    if (!ctx || !desc || !out_size) return AGES_ERR_INVALID_ARG;
    *out_size = 0;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1u) return AGES_ERR_VERSION;
    const ages_cview* views[kArrayCount] = {&desc->bindings, &desc->tracks,     &desc->sections,
                                            &desc->channels, &desc->keys,       &desc->event_keys,
                                            &desc->clips,    &desc->subs,       &desc->overrides};
    BlobHead head = {};
    head.tick_rate = desc->tick_rate;
    head.display_rate = desc->display_rate;
    head.start_tick = desc->start_tick;
    head.end_tick = desc->end_tick;
    for (uint32_t a = 0; a < kArrayCount; ++a) {
        const ages_cview& view = *views[a];
        if (view.count > kMaxCount[a]) return AGES_ERR_INVALID_ARG;
        if (view.count && (!view.data || view.stride != kStride[a])) return AGES_ERR_INVALID_ARG;
        head.count[a] = uint32_t(view.count);
    }
    const uint64_t size = blob_size_of(head.count);
    *out_size = size;
    if (!out || capacity < size) return AGES_ERR_BUFFER_TOO_SMALL;

    // Built in aligned scratch: `out` may have any alignment.
    uint8_t* blob = static_cast<uint8_t*>(ctx->host.alloc_bytes(size, 8, AGES_MEM_TEMP));
    if (!blob) return AGES_ERR_OUT_OF_MEMORY;
    memset(blob, 0, size);
    memcpy(blob + sizeof(ages_asset_header), &head, sizeof(head));
    uint8_t* p = blob + kHeadSize;
    for (uint32_t a = 0; a < kArrayCount; ++a) {
        const uint64_t bytes = uint64_t(head.count[a]) * kStride[a];
        if (bytes) memcpy(p, views[a]->data, bytes);
        p += bytes;
    }
    const AssetView v = view_of(blob);
    ages_result r = validate(v);
    if (r == AGES_OK) {
        // Auto tangents are part of the cooked keys.
        ages_cine_key* keys = const_cast<ages_cine_key*>(v.keys);
        for (uint32_t i = 0; i < v.count(kChannels); ++i) {
            const ages_cine_channel_desc& c = v.channels[i];
            if (c.kind == AGES_CINE_CHANNEL_CURVE && c.key_count)
                ages_cine_epic_auto_tangents(keys + c.first_key, c.key_count, head.tick_rate);
        }
        ages_asset_header header = {};
        header.magic = AGES_ASSET_CINE_SEQUENCE;
        header.version = AGES_CINE_ASSET_VERSION;
        header.total_size = size;
        header.content_hash = fnv1a64(blob + sizeof(header), size - sizeof(header));
        memcpy(blob, &header, sizeof(header));
        memcpy(out, blob, size);
    } else {
        // A cook rejects the caller's arguments, not stored data.
        r = AGES_ERR_INVALID_ARG;
    }
    ctx->host.free(blob);
    return r;
}

Asset* find_asset(const ages_plugin_ctx* ctx, ages_asset_id id)
{
    const uint32_t i = asset_lower_bound(ctx, id);
    return i < ctx->assets.size() && ctx->assets[i]->id == id ? ctx->assets[i] : nullptr;
}

void destroy_asset(ages_plugin_ctx* ctx, Asset* asset)
{
    drop_link(ctx, asset);
    ctx->host.free(asset->blob);
    ctx->host.destroy(asset);
}

ages_result asset_register(ages_plugin_ctx* ctx, ages_asset_id id, const void* blob, uint64_t size)
{
    if (!ctx || !id || !blob) return AGES_ERR_INVALID_ARG;
    if (find_asset(ctx, id)) return AGES_ERR_STATE;
    if (ctx->assets.size() >= AGES_CINE_MAX_ASSETS) return AGES_ERR_STATE;
    if (size < kHeadSize) return AGES_ERR_CORRUPT_DATA;
    ages_asset_header header;
    memcpy(&header, blob, sizeof(header));
    if (header.magic != AGES_ASSET_CINE_SEQUENCE || header.total_size != size) return AGES_ERR_CORRUPT_DATA;
    if (header.version != AGES_CINE_ASSET_VERSION) return AGES_ERR_VERSION;
    BlobHead head;
    memcpy(&head, static_cast<const uint8_t*>(blob) + sizeof(header), sizeof(head));
    for (uint32_t a = 0; a < kArrayCount; ++a)
        if (head.count[a] > kMaxCount[a]) return AGES_ERR_CORRUPT_DATA;
    if (blob_size_of(head.count) != size) return AGES_ERR_CORRUPT_DATA;

    uint8_t* copy = static_cast<uint8_t*>(ctx->host.alloc_bytes(size, 8, AGES_MEM_ASSET));
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, blob, size);
    ages_result r = AGES_OK;
    if (fnv1a64(copy + sizeof(header), size - sizeof(header)) != header.content_hash) r = AGES_ERR_CORRUPT_DATA;
    if (r == AGES_OK) r = validate(view_of(copy));
    Asset* asset = r == AGES_OK ? ctx->host.create<Asset>() : nullptr;
    if (r == AGES_OK && !asset) r = AGES_ERR_OUT_OF_MEMORY;
    if (r == AGES_OK) {
        *asset = Asset{id, copy, size, header.content_hash, view_of(copy), nullptr, 0};
        if (!ctx->assets.insert(asset_lower_bound(ctx, id), asset)) {
            ctx->host.destroy(asset);
            r = AGES_ERR_OUT_OF_MEMORY;
        }
    }
    if (r != AGES_OK) ctx->host.free(copy);
    return r;
}

ages_result asset_unregister(ages_plugin_ctx* ctx, ages_asset_id id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Asset* asset = find_asset(ctx, id);
    if (!asset) return AGES_ERR_NOT_FOUND;
    if (asset->players) return AGES_ERR_STATE;
    // Cached links of parents nobody plays can go; played ones keep it alive.
    for (Asset* other : ctx->assets) {
        if (other == asset || !other->linked) continue;
        bool uses = false;
        for (const Asset* dep : other->linked->deps) uses = uses || dep == asset;
        if (!uses) continue;
        if (other->players) return AGES_ERR_STATE;
        drop_link(ctx, other);
    }
    ctx->assets.remove_at(asset_lower_bound(ctx, id));
    destroy_asset(ctx, asset);
    return AGES_OK;
}

}  // namespace cine
}  // namespace ages
