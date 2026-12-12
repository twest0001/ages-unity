// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Key registry and the validation and registration of action and context blobs.

#include <string.h>

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {
namespace {

constexpr uint64_t kMaxBlob = 4u << 20;
constexpr uint32_t kMaxProfiles = 64;
constexpr uint32_t kMaxCurvePoints = AGES_INPUT_MAX_CURVE_FLOATS / 2;

// Index of the first element whose id is not below `id`.
template <class T>
uint32_t lower_bound_id(const Array<T>& a, uint32_t id)
{
    uint32_t lo = 0, hi = a.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (a[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

template <class T>
const T* find_id(const Array<T>& a, uint32_t id)
{
    const uint32_t at = lower_bound_id(a, id);
    return at < a.size() && a[at].id == id ? &a[at] : nullptr;
}

bool finite3(const float* v) { return __builtin_isfinite(v[0]) && __builtin_isfinite(v[1]) && __builtin_isfinite(v[2]); }

bool valid_curves(const ages_input_modifier_def& m, const float* floats, uint32_t float_count)
{
    uint64_t at = m.curve_first;
    for (uint32_t axis = 0; axis < 3; ++axis) {
        const uint32_t n = m.curve_count[axis];
        if (n > kMaxCurvePoints || at + uint64_t(n) * 2 > float_count) return false;
        for (uint32_t i = 1; i < n; ++i)
            if (floats[at + i * 2] < floats[at + i * 2 - 2]) return false;
        at += uint64_t(n) * 2;
    }
    return true;
}

bool valid_modifier(const ages_input_modifier_def& m, const float* floats, uint32_t float_count)
{
    if (!finite3(m.p)) return false;
    switch (m.type) {
    case AGES_INPUT_MOD_DEADZONE:
        return m.mode >= AGES_INPUT_DEADZONE_AXIAL && m.mode <= AGES_INPUT_DEADZONE_UNSCALED_RADIAL &&
               m.p[0] >= 0.f && m.p[1] > m.p[0];
    case AGES_INPUT_MOD_SMOOTH_DELTA:
        return m.mode >= AGES_INPUT_SMOOTH_LERP && m.mode <= AGES_INPUT_SMOOTH_SIN_IN_OUT;
    case AGES_INPUT_MOD_CURVE_USER:
        return valid_curves(m, floats, float_count);
    case AGES_INPUT_MOD_FOV_SCALE:
        return m.mode == AGES_INPUT_FOV_STANDARD || m.mode == AGES_INPUT_FOV_ANGLE;
    case AGES_INPUT_MOD_SWIZZLE:
        return m.mode >= AGES_INPUT_SWIZZLE_YXZ && m.mode <= AGES_INPUT_SWIZZLE_ZXY;
    default:
        return m.type >= AGES_INPUT_MOD_DEADZONE && m.type <= AGES_INPUT_MOD_SWIZZLE;
    }
}

bool valid_trigger(const ages_input_trigger_def& t)
{
    if (t.type < AGES_INPUT_TRIG_DOWN || t.type > AGES_INPUT_TRIG_CHORD) return false;  // no blockers
    if (t.flags & ~(AGES_INPUT_TRIG_ONE_SHOT | AGES_INPUT_TRIG_ON_START | AGES_INPUT_TRIG_TIME_DILATION))
        return false;
    if (!__builtin_isfinite(t.actuation) || !__builtin_isfinite(t.p0) || !__builtin_isfinite(t.p1)) return false;
    if (t.actuation < 0.f || t.p0 < 0.f || t.p1 < 0.f || t.i0 < 0) return false;
    return t.type != AGES_INPUT_TRIG_CHORD || t.action_id != AGES_INPUT_NONE;
}

bool valid_floats(const float* f, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!__builtin_isfinite(f[i])) return false;
    return true;
}

uint8_t* copy_blob(const State& s, const void* blob, uint64_t size)
{
    uint8_t* copy = static_cast<uint8_t*>(s.host.alloc_bytes(size, 8, AGES_MEM_ASSET));
    if (copy) memcpy(copy, blob, size_t(size));
    return copy;
}

ages_result parse_action(ActionAsset& a)
{
    const ages_input_action_header* h = reinterpret_cast<const ages_input_action_header*>(a.blob);
    if (h->magic != AGES_INPUT_ACTION_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h->version != AGES_INPUT_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h->total_size != a.size || h->value_type < AGES_INPUT_VALUE_BOOL || h->value_type > AGES_INPUT_VALUE_AXIS3 ||
        h->accumulation < AGES_INPUT_ACCUMULATE_HIGHEST || h->accumulation > AGES_INPUT_ACCUMULATE_SUM ||
        (h->flags & ~(AGES_INPUT_ACTION_TRIGGER_WHEN_PAUSED | AGES_INPUT_ACTION_CONSUME_INPUT |
                      AGES_INPUT_ACTION_RESERVE_ALL)) ||
        h->modifier_count > AGES_INPUT_MAX_MODIFIERS || h->trigger_count > AGES_INPUT_MAX_TRIGGERS ||
        h->curve_float_count > AGES_INPUT_MAX_CURVE_FLOATS)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t expected = sizeof(*h) + uint64_t(h->modifier_count) * sizeof(ages_input_modifier_def) +
                              uint64_t(h->trigger_count) * sizeof(ages_input_trigger_def) +
                              uint64_t(h->curve_float_count) * sizeof(float);
    if (expected != a.size) return AGES_ERR_CORRUPT_DATA;

    a.header = h;
    a.modifiers = reinterpret_cast<const ages_input_modifier_def*>(a.blob + sizeof(*h));
    a.triggers = reinterpret_cast<const ages_input_trigger_def*>(a.modifiers + h->modifier_count);
    a.floats = reinterpret_cast<const float*>(a.triggers + h->trigger_count);
    if (!valid_floats(a.floats, h->curve_float_count)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->modifier_count; ++i)
        if (!valid_modifier(a.modifiers[i], a.floats, h->curve_float_count)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->trigger_count; ++i)
        if (!valid_trigger(a.triggers[i])) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result parse_context(const State& s, ContextAsset& c)
{
    const ages_input_context_header* h = reinterpret_cast<const ages_input_context_header*>(c.blob);
    if (h->magic != AGES_INPUT_CONTEXT_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h->version != AGES_INPUT_ASSET_VERSION) return AGES_ERR_VERSION;
    const uint32_t max_chain = AGES_INPUT_MAX_MAPPINGS_PER_PLAYER * AGES_INPUT_MAX_TRIGGERS;
    if (h->total_size != c.size ||
        (h->flags & ~(AGES_INPUT_CONTEXT_COUNT_REGISTRATIONS | AGES_INPUT_CONTEXT_FILTER_BY_MODE)) ||
        h->profile_count < 1 || h->profile_count > kMaxProfiles ||
        h->mapping_count > AGES_INPUT_MAX_MAPPINGS_PER_PLAYER || h->modifier_count > max_chain ||
        h->trigger_count > max_chain || h->curve_float_count > AGES_INPUT_MAX_CURVE_FLOATS ||
        h->query_size > AGES_INPUT_MAX_QUERY_BYTES)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t query_padded = (uint64_t(h->query_size) + 3u) & ~uint64_t(3);
    const uint64_t expected = sizeof(*h) + uint64_t(h->profile_count) * sizeof(ages_input_profile_def) +
                              uint64_t(h->mapping_count) * sizeof(ages_input_mapping_def) +
                              uint64_t(h->modifier_count) * sizeof(ages_input_modifier_def) +
                              uint64_t(h->trigger_count) * sizeof(ages_input_trigger_def) +
                              uint64_t(h->curve_float_count) * sizeof(float) + query_padded;
    if (expected != c.size) return AGES_ERR_CORRUPT_DATA;

    c.header = h;
    c.profiles = reinterpret_cast<const ages_input_profile_def*>(c.blob + sizeof(*h));
    c.mappings = reinterpret_cast<const ages_input_mapping_def*>(c.profiles + h->profile_count);
    c.modifiers = reinterpret_cast<const ages_input_modifier_def*>(c.mappings + h->mapping_count);
    c.triggers = reinterpret_cast<const ages_input_trigger_def*>(c.modifiers + h->modifier_count);
    c.floats = reinterpret_cast<const float*>(c.triggers + h->trigger_count);
    c.query = reinterpret_cast<const uint8_t*>(c.floats + h->curve_float_count);

    if (c.profiles[0].profile_id != 0 || !valid_floats(c.floats, h->curve_float_count)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->profile_count; ++i) {
        const ages_input_profile_def& p = c.profiles[i];
        if (uint64_t(p.first_mapping) + p.mapping_count > h->mapping_count) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h->mapping_count; ++i) {
        const ages_input_mapping_def& m = c.mappings[i];
        if (m.flags != 0 || m.modifier_count > AGES_INPUT_MAX_MODIFIERS ||
            m.trigger_count > AGES_INPUT_MAX_TRIGGERS ||
            uint64_t(m.first_modifier) + m.modifier_count > h->modifier_count ||
            uint64_t(m.first_trigger) + m.trigger_count > h->trigger_count)
            return AGES_ERR_CORRUPT_DATA;
        if (!find_action(s, m.action_id)) return AGES_ERR_NOT_FOUND;
    }
    for (uint32_t i = 0; i < h->modifier_count; ++i)
        if (!valid_modifier(c.modifiers[i], c.floats, h->curve_float_count)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->trigger_count; ++i)
        if (!valid_trigger(c.triggers[i])) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

// Insert or replace in id order; frees the replaced blob.
template <class T>
ages_result store(const State& s, Array<T>& a, const T& asset, uint32_t limit)
{
    const uint32_t at = lower_bound_id(a, asset.id);
    if (at < a.size() && a[at].id == asset.id) {
        s.host.free(a[at].blob);
        a[at] = asset;
        return AGES_OK;
    }
    if (a.size() >= limit || !a.insert(at, asset)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

}  // namespace

const ages_input_key_desc* find_key(const State& s, uint32_t key_id) { return find_id(s.keys, key_id); }
const ActionAsset* find_action(const State& s, uint32_t action_id) { return find_id(s.actions, action_id); }
const ContextAsset* find_context(const State& s, uint32_t context_id) { return find_id(s.contexts, context_id); }

ages_result register_keys(State& s, const ages_input_key_desc* keys, uint32_t count)
{
    if (!keys && count) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_input_key_desc& k = keys[i];
        if (k.id == AGES_INPUT_NONE || k.id == AGES_INPUT_KEY_ANY || k.virtual_of == k.id ||
            k.value_type < AGES_INPUT_VALUE_BOOL || k.value_type > AGES_INPUT_VALUE_AXIS3 || (k.flags & ~127u)) {
            if (result == AGES_OK) result = AGES_ERR_INVALID_ARG;
            continue;
        }
        const uint32_t at = lower_bound_id(s.keys, k.id);
        if (at < s.keys.size() && s.keys[at].id == k.id) s.keys[at] = k;
        else if (s.keys.size() >= AGES_INPUT_MAX_KEYS || !s.keys.insert(at, k)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return result;
}

ages_result register_action(State& s, uint32_t action_id, const void* blob, uint64_t size)
{
    if (action_id == AGES_INPUT_NONE || !blob) return AGES_ERR_INVALID_ARG;
    if (size < sizeof(ages_input_action_header) || size > kMaxBlob) return AGES_ERR_CORRUPT_DATA;
    ActionAsset a{};
    a.id = action_id;
    a.size = uint32_t(size);
    a.blob = copy_blob(s, blob, size);
    if (!a.blob) return AGES_ERR_OUT_OF_MEMORY;
    ages_result r = parse_action(a);
    if (r == AGES_OK) r = store(s, s.actions, a, AGES_INPUT_MAX_ACTIONS);
    if (r != AGES_OK) s.host.free(a.blob);
    return r;
}

ages_result unregister_action(State& s, uint32_t action_id)
{
    const uint32_t at = lower_bound_id(s.actions, action_id);
    if (at >= s.actions.size() || s.actions[at].id != action_id) return AGES_ERR_NOT_FOUND;
    for (const ContextAsset& c : s.contexts)
        for (uint32_t i = 0; i < c.header->mapping_count; ++i)
            if (c.mappings[i].action_id == action_id) return AGES_ERR_STATE;
    s.host.free(s.actions[at].blob);
    s.actions.remove_at(at);
    return AGES_OK;
}

ages_result register_context(State& s, uint32_t context_id, const void* blob, uint64_t size)
{
    if (context_id == AGES_INPUT_NONE || !blob) return AGES_ERR_INVALID_ARG;
    if (size < sizeof(ages_input_context_header) || size > kMaxBlob) return AGES_ERR_CORRUPT_DATA;
    ContextAsset c{};
    c.id = context_id;
    c.size = uint32_t(size);
    c.blob = copy_blob(s, blob, size);
    if (!c.blob) return AGES_ERR_OUT_OF_MEMORY;
    ages_result r = parse_context(s, c);
    if (r == AGES_OK) r = store(s, s.contexts, c, AGES_INPUT_MAX_CONTEXTS);
    if (r != AGES_OK) s.host.free(c.blob);
    return r;
}

ages_result unregister_context(State& s, uint32_t context_id)
{
    const uint32_t at = lower_bound_id(s.contexts, context_id);
    if (at >= s.contexts.size() || s.contexts[at].id != context_id) return AGES_ERR_NOT_FOUND;
    s.host.free(s.contexts[at].blob);
    s.contexts.remove_at(at);
    return AGES_OK;
}

void free_assets(State& s)
{
    for (const ActionAsset& a : s.actions) s.host.free(a.blob);
    for (const ContextAsset& c : s.contexts) s.host.free(c.blob);
    s.actions.reset();
    s.contexts.reset();
}

}  // namespace input
}  // namespace ages
