// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Movement sets: cooking, validation and registration. Registered blobs are
// untrusted input.
//
// Blob (little-endian, every section 8-byte aligned):
//   SetHeader
//   ModeRecord[mode_count]
//   CurveRecord[curve_count]
//   common settings, stance settings, each mode's settings (their stored sizes)
//   curve samples (float)
// Settings stored shorter than the current struct (an older cook) are completed
// with the defaults.
#include "src/runtime.hpp"

namespace ages {
namespace move {

namespace {

constexpr uint32_t kSetMagic = AGES_FOURCC('A', 'G', 'M', 'S');
constexpr uint32_t kSetVersion = 1;
constexpr uint32_t kMaxSettingsBytes = 512;

struct SetHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t total_size;
    uint32_t crc;  // of the whole blob with this field zero
    uint32_t mode_count;
    uint32_t curve_count;
    uint32_t default_mode;
    uint32_t sample_floats;
    uint32_t common_size;
    uint32_t stance_size;
    uint32_t _pad0[2];
};
struct ModeRecord {
    uint32_t name_id;
    int32_t kind;
    uint32_t settings_size;
    uint32_t _pad0;
    ages_tag_set tags;
};
struct CurveRecord {
    uint32_t id;
    uint32_t components;
    uint32_t sample_count;
    uint32_t sample_offset;  // in floats
    float t0, t1;
};
static_assert(sizeof(SetHeader) == 48 && sizeof(ModeRecord) == 48 && sizeof(CurveRecord) == 24, "layout");

uint32_t round8(uint32_t n) { return (n + 7u) & ~7u; }

uint32_t set_crc(const uint8_t* data, uint64_t size)
{
    SetHeader h;
    memcpy(&h, data, sizeof(h));
    h.crc = 0;
    return crc32(data + sizeof(h), size - sizeof(h), crc32(&h, sizeof(h)));
}

uint32_t settings_full_size(int32_t kind)
{
    switch (kind) {
    case AGES_MOVE_SETTINGS_COMMON: return sizeof(ages_move_common_settings);
    case AGES_MOVE_SETTINGS_STANCE: return sizeof(ages_move_stance_settings);
    case AGES_MOVE_MODE_WALKING: return sizeof(ages_move_walking_settings);
    case AGES_MOVE_MODE_FALLING: return sizeof(ages_move_falling_settings);
    case AGES_MOVE_MODE_FLYING: return sizeof(ages_move_flying_settings);
    case AGES_MOVE_MODE_NAV_WALKING: return sizeof(ages_move_nav_walking_settings);
    default: return 0;
    }
}

// Defaults overlaid with the first `size` bytes of `src` (null: defaults only).
ages_result complete_settings(const ages_space& space, int32_t kind, const void* src, uint32_t size, void* out)
{
    const uint32_t full = settings_full_size(kind);
    memset(out, 0, full);
    memcpy(out, &full, sizeof(full));
    ages_result r = sim::default_settings(kind, space.meters_per_unit, out);
    if (r != AGES_OK) return r;
    if (src) {
        if (size < 8 || size > full) return AGES_ERR_INVALID_ARG;
        memcpy(out, src, size);
        const uint32_t head[2] = {full, AGES_MOVE_DEFS_VERSION};
        memcpy(out, head, sizeof(head));
    }
    return sim::validate_settings(kind, out, full);
}

ages_result check_modes(const Set& s)
{
    const sim::SetView& v = s.view;
    bool ground_needed = false, air_needed = false;
    for (uint32_t i = 0; i < v.mode_count; ++i) {
        const int32_t kind = v.modes[i].kind;
        if (kind == AGES_MOVE_MODE_WALKING || kind == AGES_MOVE_MODE_NAV_WALKING) air_needed = true;
        if (kind == AGES_MOVE_MODE_FALLING) ground_needed = true;
        for (uint32_t k = 0; k < i; ++k)
            if (v.modes[k].name_id == v.modes[i].name_id) return AGES_ERR_CORRUPT_DATA;
        if (v.modes[i].name_id == 0 || v.modes[i].tags.count > AGES_TAG_SET_MAX) return AGES_ERR_CORRUPT_DATA;
    }
    if (v.find_mode(v.default_mode) < 0) return AGES_ERR_NOT_FOUND;
    // Mode references between settings. 0 = none; swimming is not required.
    if (ground_needed && v.common->ground_mode && v.find_mode(v.common->ground_mode) < 0) return AGES_ERR_NOT_FOUND;
    if (air_needed && v.common->air_mode && v.find_mode(v.common->air_mode) < 0) return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

// Builds `out` from a blob. Every length is checked before it is used.
ages_result parse_set(const ages_space& space, const uint8_t* data, uint64_t size, Set& out)
{
    SetHeader h;
    if (size < sizeof(h) || size > (1u << 22)) return AGES_ERR_CORRUPT_DATA;
    memcpy(&h, data, sizeof(h));
    if (h.magic != kSetMagic || h.total_size != size || set_crc(data, size) != h.crc) return AGES_ERR_CORRUPT_DATA;
    if (h.version != kSetVersion) return AGES_ERR_VERSION;
    if (h.mode_count == 0 || h.mode_count > kMaxModes || h.curve_count > kMaxCurves
        || h.sample_floats > kMaxCurves * AGES_MOVE_MAX_CURVE_SAMPLES * 3u || h.common_size < 8
        || h.common_size > sizeof(ages_move_common_settings) || h.stance_size < 8
        || h.stance_size > sizeof(ages_move_stance_settings) || h._pad0[0] || h._pad0[1])
        return AGES_ERR_CORRUPT_DATA;

    uint64_t at = sizeof(h);
    ModeRecord modes[kMaxModes];
    CurveRecord curves[kMaxCurves];
    const uint64_t records = uint64_t(h.mode_count) * sizeof(ModeRecord)
        + uint64_t(h.curve_count) * sizeof(CurveRecord);
    if (records > size - at) return AGES_ERR_CORRUPT_DATA;
    memcpy(modes, data + at, h.mode_count * sizeof(ModeRecord));
    at += h.mode_count * sizeof(ModeRecord);
    if (h.curve_count) memcpy(curves, data + at, h.curve_count * sizeof(CurveRecord));
    at += h.curve_count * sizeof(CurveRecord);

    // Size the arena once, so the pointers into it stay valid.
    uint64_t words = (round8(sizeof(ages_move_common_settings)) + round8(sizeof(ages_move_stance_settings))) / 8;
    uint64_t body = uint64_t(round8(h.common_size)) + round8(h.stance_size);
    for (uint32_t i = 0; i < h.mode_count; ++i) {
        const uint32_t full = settings_full_size(modes[i].kind);
        if (modes[i].kind == AGES_MOVE_MODE_SWIMMING) return AGES_ERR_UNSUPPORTED;
        if (!full || modes[i].kind > AGES_MOVE_MODE_NAV_WALKING || modes[i].settings_size < 8
            || modes[i].settings_size > full || modes[i].settings_size > kMaxSettingsBytes || modes[i]._pad0)
            return AGES_ERR_CORRUPT_DATA;
        words += round8(full) / 8;
        body += round8(modes[i].settings_size);
    }
    body += round8(h.sample_floats * 4u);
    if (body != size - at) return AGES_ERR_CORRUPT_DATA;
    const uint64_t sample_words = round8(h.sample_floats * 4u) / 8;
    words += sample_words;
    if (!out.storage.resize(uint32_t(words))) return AGES_ERR_OUT_OF_MEMORY;
    uint64_t* arena = out.storage.data();

    auto take = [&](int32_t kind, uint32_t stored, const void** settings) -> ages_result {
        const ages_result r = complete_settings(space, kind, data + at, stored, arena);
        *settings = arena;
        arena += round8(settings_full_size(kind)) / 8;
        at += round8(stored);
        return r == AGES_ERR_INVALID_ARG ? AGES_ERR_CORRUPT_DATA : r;
    };

    const void* settings = nullptr;
    ages_result r = take(AGES_MOVE_SETTINGS_COMMON, h.common_size, &settings);
    if (r != AGES_OK) return r;
    out.view.common = static_cast<const ages_move_common_settings*>(settings);
    r = take(AGES_MOVE_SETTINGS_STANCE, h.stance_size, &settings);
    if (r != AGES_OK) return r;
    out.view.stance = static_cast<const ages_move_stance_settings*>(settings);
    for (uint32_t i = 0; i < h.mode_count; ++i) {
        sim::ModeView& m = out.modes[i];
        m.name_id = modes[i].name_id;
        m.kind = modes[i].kind;
        m.tags = modes[i].tags;
        r = take(modes[i].kind, modes[i].settings_size, &m.settings);
        if (r != AGES_OK) return r;
    }

    float* samples = reinterpret_cast<float*>(arena);
    if (h.sample_floats) memcpy(samples, data + at, h.sample_floats * 4u);
    for (uint32_t i = 0; i < h.sample_floats; ++i)
        if (!__builtin_isfinite(samples[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.curve_count; ++i) {
        const CurveRecord& c = curves[i];
        if (c.id == 0 || (c.components != 1 && c.components != 3) || c.sample_count < 2
            || c.sample_count > AGES_MOVE_MAX_CURVE_SAMPLES || !(c.t1 > c.t0) || !__builtin_isfinite(c.t0)
            || !__builtin_isfinite(c.t1) || c.sample_offset > h.sample_floats
            || uint64_t(c.sample_count) * c.components > h.sample_floats - c.sample_offset)
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < i; ++k)
            if (curves[k].id == c.id) return AGES_ERR_CORRUPT_DATA;
        out.curves[i] = sim::CurveView{c.id, c.components, c.sample_count, c.t0, c.t1, samples + c.sample_offset};
    }
    out.view.modes = out.modes;
    out.view.mode_count = h.mode_count;
    out.view.default_mode = h.default_mode;
    out.view.curves = out.curves;
    out.view.curve_count = h.curve_count;
    r = check_modes(out);
    if (r != AGES_OK) return r;
    return out.blob.append(data, uint32_t(size)) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

// A character whose registered set changed keeps what is still valid. History is
// dropped: its states and commands may refer to what the new set no longer has.
void adopt_set(Character& c, const Set& set)
{
    c.set = &set;
    ages_move_sync_state sync;
    sync_of(c.state, sync);
    if (set.view.find_mode(sync.mode) < 0) {
        sync.mode = set.view.default_mode;
        sim::set_sync_state(set.view, c.state, sync);
    } else if (!sim::validate_state(set.view, c.state)) {
        sim::set_sync_state(set.view, c.state, sync);
    }
    if (c.desc.start_mode && set.view.find_mode(c.desc.start_mode) < 0) c.desc.start_mode = 0;
    for (uint32_t i = 0; i < c.world->desc.history_capacity; ++i) c.history[i].tick = AGES_MOVE_NO_TICK;
    c.commands.clear();
}

}  // namespace

ages_result settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    return sim::default_settings(kind, ctx->space.meters_per_unit, out);
}

ages_result set_cook(ages_plugin_ctx* ctx, const ages_move_set_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write || desc->size < sizeof(*desc) || desc->version != AGES_MOVE_SET_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    if (!desc->modes || desc->mode_count == 0 || desc->mode_count > kMaxModes || desc->curve_count > kMaxCurves
        || (desc->curve_count && !desc->curves))
        return AGES_ERR_INVALID_ARG;

    SetHeader h = {};
    h.magic = kSetMagic;
    h.version = kSetVersion;
    h.mode_count = desc->mode_count;
    h.curve_count = desc->curve_count;
    h.default_mode = desc->default_mode;
    h.common_size = sizeof(ages_move_common_settings);
    h.stance_size = sizeof(ages_move_stance_settings);

    Array<uint8_t> buf(ctx->host, AGES_MEM_TEMP);
    const uint64_t records = desc->mode_count * sizeof(ModeRecord) + desc->curve_count * sizeof(CurveRecord);
    if (!buf.resize(uint32_t(sizeof(h) + records))) return AGES_ERR_OUT_OF_MEMORY;

    // Appends a completed settings struct, padded to 8.
    auto put = [&](int32_t kind, const void* src) -> ages_result {
        alignas(8) uint8_t tmp[kMaxSettingsBytes];
        const uint32_t full = settings_full_size(kind);
        uint32_t size = 0;
        if (src) memcpy(&size, src, sizeof(size));
        const ages_result r = complete_settings(ctx->space, kind, src, size < full ? size : full, tmp);
        if (r != AGES_OK) return r;
        const uint32_t at = buf.size();
        if (!buf.resize(at + round8(full))) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(buf.data() + at, tmp, full);
        return AGES_OK;
    };

    ages_result r = put(AGES_MOVE_SETTINGS_COMMON, desc->common_settings);
    if (r != AGES_OK) return r;
    r = put(AGES_MOVE_SETTINGS_STANCE, desc->stance_settings);
    if (r != AGES_OK) return r;
    for (uint32_t i = 0; i < desc->mode_count; ++i) {
        const ages_move_mode_desc& m = desc->modes[i];
        if (m.kind == AGES_MOVE_MODE_SWIMMING) return AGES_ERR_UNSUPPORTED;
        if (m.kind < AGES_MOVE_MODE_WALKING || m.kind > AGES_MOVE_MODE_NAV_WALKING) return AGES_ERR_INVALID_ARG;
        ModeRecord rec = {};
        rec.name_id = m.name_id;
        rec.kind = m.kind;
        rec.settings_size = settings_full_size(m.kind);
        rec.tags = m.tags;
        memcpy(buf.data() + sizeof(h) + i * sizeof(rec), &rec, sizeof(rec));
        r = put(m.kind, m.settings);
        if (r != AGES_OK) return r;
    }

    uint32_t floats = 0;
    for (uint32_t i = 0; i < desc->curve_count; ++i) {
        const ages_move_curve_desc& c = desc->curves[i];
        if (!c.samples || (c.components != 1 && c.components != 3) || c.sample_count < 2
            || c.sample_count > AGES_MOVE_MAX_CURVE_SAMPLES)
            return AGES_ERR_INVALID_ARG;
        const CurveRecord rec = {c.id, c.components, c.sample_count, floats, c.t0, c.t1};
        memcpy(buf.data() + sizeof(h) + desc->mode_count * sizeof(ModeRecord) + i * sizeof(rec), &rec, sizeof(rec));
        const uint32_t n = c.sample_count * c.components;
        const uint32_t at = buf.size();
        if (!buf.resize(at + n * 4u)) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(buf.data() + at, c.samples, n * 4u);
        floats += n;
    }
    if (!buf.resize(round8(buf.size()))) return AGES_ERR_OUT_OF_MEMORY;
    h.sample_floats = floats;
    h.total_size = buf.size();
    memcpy(buf.data(), &h, sizeof(h));
    h.crc = set_crc(buf.data(), buf.size());
    memcpy(buf.data(), &h, sizeof(h));

    // One validation path: what cannot be registered is not cooked.
    Set check(ctx->host);
    r = parse_set(ctx->space, buf.data(), buf.size(), check);
    if (r != AGES_OK) return r == AGES_ERR_CORRUPT_DATA ? AGES_ERR_INVALID_ARG : r;
    return out->write(out->user, buf.data(), buf.size());
}

ages_result asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob)
{
    if (!ctx || !blob.data || blob.stride != 1) return AGES_ERR_INVALID_ARG;
    const uint32_t at = ctx->set_lower_bound(asset_id);
    Set* old = at < ctx->sets.size() && ctx->sets[at]->id == asset_id ? ctx->sets[at] : nullptr;
    if (old && old->blob.size() == blob.count && memcmp(old->blob.data(), blob.data, blob.count) == 0) return AGES_OK;
    if (old) {
        // A replaced set takes effect at a tick boundary, never in the middle of one.
        for (uint32_t i = 0; i < ctx->character_pool.size(); ++i) {
            const Character& c = *ctx->characters[ctx->character_pool.index_at(i)];
            if (c.set == old && c.world->in_tick) return AGES_ERR_STATE;
        }
    }

    Set* set = ctx->host.create<Set>(ctx->host);
    if (!set) return AGES_ERR_OUT_OF_MEMORY;
    set->id = asset_id;
    const ages_result r = parse_set(ctx->space, static_cast<const uint8_t*>(blob.data), blob.count, *set);
    if (r != AGES_OK) {
        ctx->host.destroy(set);
        return r;
    }
    if (!old) {
        if (!ctx->sets.insert(at, set)) {
            ctx->host.destroy(set);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }
    uint32_t users = 0;
    for (uint32_t i = 0; i < ctx->character_pool.size(); ++i) {
        Character& c = *ctx->characters[ctx->character_pool.index_at(i)];
        if (c.set != old) continue;
        ++users;
        adopt_set(c, *set);
    }
    if (users)
        ctx->host.logf(AGES_LOG_INFO, "move", "set %llu changed: %u characters use it from the next tick",
                       static_cast<unsigned long long>(asset_id), users);
    ctx->sets[at] = set;
    ctx->host.destroy(old);
    return AGES_OK;
}

ages_result asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = ctx->set_lower_bound(asset_id);
    if (at >= ctx->sets.size() || ctx->sets[at]->id != asset_id) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < ctx->character_pool.size(); ++i)
        if (ctx->characters[ctx->character_pool.index_at(i)]->set == ctx->sets[at]) return AGES_ERR_STATE;
    ctx->host.destroy(ctx->sets[at]);
    ctx->sets.remove_at(at);
    return AGES_OK;
}

void sets_clear(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->sets.size(); ++i) ctx->host.destroy(ctx->sets[i]);
    ctx->sets.clear();
}

}  // namespace move
}  // namespace ages
