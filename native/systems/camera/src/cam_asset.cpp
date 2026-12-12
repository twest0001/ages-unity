// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cooked camera set and the registry. Blob: header, then rigs, nodes,
// transitions, shakes, oscillators, rules; every element size is a multiple of 8.
// Blobs are untrusted: register runs the same validation as the cooker.
#include "src/cam_internal.hpp"

namespace ages {
namespace camera {
namespace {

constexpr uint32_t kMagic = AGES_FOURCC('C', 'A', 'M', 'B');
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxShakes = 256, kMaxRules = 256;

struct Header {
    uint32_t magic, version, crc, fov_axis;
    uint32_t rig_count, node_count, transition_count, shake_count, oscillator_count, rule_count;
    uint32_t first_shared_transition, shared_transition_count, default_rig, pad;
};
static_assert(sizeof(Header) == 56, "cooked header layout");

bool finite_floats(const float* f, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (!__builtin_isfinite(f[i])) return false;
    return true;
}

bool in_range(uint32_t first, uint32_t count, uint32_t size) { return first <= size && count <= size - first; }

bool valid_blend(const ages_camera_blend& b)
{
    return b.type >= AGES_CAMERA_BLEND_POP && b.type <= AGES_CAMERA_BLEND_ORBIT && b.easing >= 0 &&
           b.easing < AGES_CAMERA_EASING_COUNT && finite_floats(&b.duration, 1);
}

bool valid_counts(const ages_camera_epic_set& s)
{
    return s.rig_count <= AGES_CAMERA_MAX_RIGS && s.node_count <= AGES_CAMERA_MAX_RIGS * AGES_CAMERA_MAX_NODES &&
           s.transition_count <= AGES_CAMERA_MAX_TRANSITIONS && s.shake_count <= kMaxShakes &&
           s.oscillator_count <= kMaxShakes * AGES_CAMERA_MAX_OSCILLATORS && s.rule_count <= kMaxRules;
}

const char* validate(const ages_camera_epic_set& s, int32_t fov_axis)
{
    if (fov_axis != AGES_CAMERA_FOV_VERTICAL && fov_axis != AGES_CAMERA_FOV_HORIZONTAL) return "bad fov_axis";
    if (!in_range(s.first_shared_transition, s.shared_transition_count, s.transition_count))
        return "shared transitions out of range";
    for (uint32_t i = 0; i < s.rig_count; ++i) {
        const ages_camera_rig& r = s.rigs[i];
        if (r.name == 0) return "rig without a name";
        for (uint32_t k = 0; k < i; ++k)
            if (s.rigs[k].name == r.name) return "duplicate rig name";
        if (r.layer < AGES_CAMERA_LAYER_BASE || r.layer > AGES_CAMERA_LAYER_VISUAL) return "bad rig layer";
        if (r.node_count > AGES_CAMERA_MAX_NODES || !in_range(r.first_node, r.node_count, s.node_count))
            return "rig nodes out of range";
        if (!in_range(r.first_enter, r.enter_count, s.transition_count) ||
            !in_range(r.first_exit, r.exit_count, s.transition_count))
            return "rig transitions out of range";
        if (r.tag_count > AGES_CAMERA_MAX_TAGS) return "too many rig tags";
    }
    for (uint32_t i = 0; i < s.node_count; ++i) {
        const ages_camera_node& n = s.nodes[i];
        if (n.type < 1 || n.type >= AGES_CAMERA_NODE_TYPE_COUNT) return "unknown node type";
        if (n.bind_count > 4) return "too many bindings";
        for (uint32_t b = 0; b < n.bind_count; ++b)
            if (n.bind_slot[b] >= 24) return "bind slot out of range";
        if (!finite_floats(n.p, 24)) return "node value is not finite";
    }
    for (uint32_t i = 0; i < s.transition_count; ++i)
        if (!valid_blend(s.transitions[i].blend)) return "bad transition blend";
    for (uint32_t i = 0; i < s.shake_count; ++i) {
        const ages_camera_shake_desc& d = s.shakes[i];
        if (d.oscillator_count > AGES_CAMERA_MAX_OSCILLATORS ||
            !in_range(d.first_oscillator, d.oscillator_count, s.oscillator_count))
            return "shake oscillators out of range";
        if (d.play_space < AGES_CAMERA_PLAY_CAMERA_LOCAL || d.play_space > AGES_CAMERA_PLAY_USER) return "bad play space";
        if (!finite_floats(&d.duration, 3)) return "shake time is not finite";
    }
    for (uint32_t i = 0; i < s.oscillator_count; ++i) {
        const ages_camera_oscillator& o = s.oscillators[i];
        if (o.channel < 0 || o.channel >= AGES_CAMERA_CHANNEL_COUNT) return "bad oscillator channel";
        if (!finite_floats(&o.amplitude, 2)) return "oscillator value is not finite";
    }
    for (uint32_t i = 0; i < s.rule_count; ++i) {
        const ages_camera_rig* rig = ages_camera_epic_find_rig(&s, s.rules[i].rig);
        if (!rig || rig->layer != AGES_CAMERA_LAYER_MAIN) return "a rule must name a main layer rig";
    }
    if (s.default_rig) {
        const ages_camera_rig* rig = ages_camera_epic_find_rig(&s, s.default_rig);
        if (!rig || rig->layer != AGES_CAMERA_LAYER_MAIN) return "default_rig must name a main layer rig";
    }
    return nullptr;
}

uint32_t layout_hash(const ages_camera_epic_set& s, const ages_camera_rig& r)
{
    uint32_t h = 2166136261u;
    h = (h ^ r.node_count) * 16777619u;
    for (uint32_t n = 0; n < r.node_count; ++n) h = (h ^ uint32_t(s.nodes[r.first_node + n].type)) * 16777619u;
    return h;
}

// Point `s` at the arrays following the header. False if the sizes do not add up.
bool map_blob(const uint8_t* data, uint64_t size, ages_camera_epic_set* s, Header* header)
{
    if (size < sizeof(Header)) return false;
    memcpy(header, data, sizeof(Header));
    *s = ages_camera_epic_set{};
    s->rig_count = header->rig_count;
    s->node_count = header->node_count;
    s->transition_count = header->transition_count;
    s->shake_count = header->shake_count;
    s->oscillator_count = header->oscillator_count;
    s->rule_count = header->rule_count;
    s->first_shared_transition = header->first_shared_transition;
    s->shared_transition_count = header->shared_transition_count;
    s->default_rig = header->default_rig;
    s->fov_axis = int32_t(header->fov_axis);
    if (!valid_counts(*s)) return false;
    uint64_t at = sizeof(Header);
    s->rigs = reinterpret_cast<const ages_camera_rig*>(data + at);
    at += uint64_t(s->rig_count) * sizeof(ages_camera_rig);
    s->nodes = reinterpret_cast<const ages_camera_node*>(data + at);
    at += uint64_t(s->node_count) * sizeof(ages_camera_node);
    s->transitions = reinterpret_cast<const ages_camera_transition*>(data + at);
    at += uint64_t(s->transition_count) * sizeof(ages_camera_transition);
    s->shakes = reinterpret_cast<const ages_camera_shake_desc*>(data + at);
    at += uint64_t(s->shake_count) * sizeof(ages_camera_shake_desc);
    s->oscillators = reinterpret_cast<const ages_camera_oscillator*>(data + at);
    at += uint64_t(s->oscillator_count) * sizeof(ages_camera_oscillator);
    s->rules = reinterpret_cast<const ages_camera_rule*>(data + at);
    at += uint64_t(s->rule_count) * sizeof(ages_camera_rule);
    return at == size;
}

template <class T>
bool append(Array<uint8_t>& out, const T* data, uint32_t count)
{
    return count == 0 || out.append(reinterpret_cast<const uint8_t*>(data), uint32_t(count * sizeof(T)));
}

} // namespace

SetRec* find_set(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    for (SetRec* s : ctx->sets)
        if (s->asset_id == asset_id) return s;
    return nullptr;
}

const ages_camera_shake_desc* find_shake(const ages_camera_epic_set& set, uint32_t name)
{
    for (uint32_t i = 0; i < set.shake_count; ++i)
        if (set.shakes[i].name == name) return &set.shakes[i];
    return nullptr;
}

ages_result AGES_CALL set_cook(ages_plugin_ctx* ctx, const ages_camera_set_desc* d, const ages_writer* out)
{
    if (!ctx || !d || !out || !out->write || d->size < sizeof(*d)) return AGES_ERR_INVALID_ARG;
    if (d->version != AGES_CAMERA_SET_DESC_VERSION) return AGES_ERR_VERSION;
    ages_camera_epic_set s = {};
    s.rigs = d->rigs;
    s.nodes = d->nodes;
    s.transitions = d->transitions;
    s.shakes = d->shakes;
    s.oscillators = d->oscillators;
    s.rules = d->rules;
    s.rig_count = d->rig_count;
    s.node_count = d->node_count;
    s.transition_count = d->transition_count;
    s.shake_count = d->shake_count;
    s.oscillator_count = d->oscillator_count;
    s.rule_count = d->rule_count;
    s.first_shared_transition = d->first_shared_transition;
    s.shared_transition_count = d->shared_transition_count;
    s.default_rig = d->default_rig;
    s.fov_axis = d->fov_axis;
    if (!valid_counts(s) || (s.rig_count && !s.rigs) || (s.node_count && !s.nodes) || (s.transition_count && !s.transitions) ||
        (s.shake_count && !s.shakes) || (s.oscillator_count && !s.oscillators) || (s.rule_count && !s.rules)) {
        ctx->host.logf(AGES_LOG_ERROR, "camera", "set_cook: counts over the limits or a null array");
        return AGES_ERR_INVALID_ARG;
    }
    if (const char* error = validate(s, d->fov_axis)) {
        ctx->host.logf(AGES_LOG_ERROR, "camera", "set_cook: %s", error);
        return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < s.rig_count; ++i) {
        const ages_camera_rig& r = s.rigs[i];
        for (uint32_t n = 0; n < r.node_count; ++n) {
            const ages_camera_node& node = s.nodes[r.first_node + n];
            if (node.type == AGES_CAMERA_NODE_COLLISION_PUSH && (node.flags & AGES_CAMERA_COLLISION_SAME_FRAME) &&
                r.layer != AGES_CAMERA_LAYER_GLOBAL)
                ctx->host.logf(AGES_LOG_WARN, "camera", "set_cook: same-frame collision is ignored outside the global layer");
        }
    }

    Header h = {kMagic, kVersion, 0, uint32_t(s.fov_axis), s.rig_count, s.node_count, s.transition_count, s.shake_count,
                s.oscillator_count, s.rule_count, s.first_shared_transition, s.shared_transition_count, s.default_rig, 0};
    Array<uint8_t> blob(ctx->host);
    if (!append(blob, &h, 1) || !append(blob, s.rigs, s.rig_count) || !append(blob, s.nodes, s.node_count) ||
        !append(blob, s.transitions, s.transition_count) || !append(blob, s.shakes, s.shake_count) ||
        !append(blob, s.oscillators, s.oscillator_count) || !append(blob, s.rules, s.rule_count))
        return AGES_ERR_OUT_OF_MEMORY;
    h.crc = crc32(blob.data() + sizeof(Header), blob.size() - sizeof(Header));
    memcpy(blob.data(), &h, sizeof(h));
    return out->write(out->user, blob.data(), blob.size());
}

ages_result AGES_CALL asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cview blob)
{
    if (!ctx || !asset_id || !blob.data) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    const uint64_t size = blob.count * (blob.stride ? blob.stride : 1);
    if (size < sizeof(Header) || size > (1u << 26) || size % 8) return AGES_ERR_CORRUPT_DATA;

    SetRec* rec = ctx->host.create<SetRec>(ctx->host);
    if (!rec) return AGES_ERR_OUT_OF_MEMORY;
    rec->asset_id = asset_id;
    const auto fail = [&](ages_result result) {
        ctx->host.destroy(rec);
        return result;
    };
    if (!rec->words.resize(uint32_t(size / 8))) return fail(AGES_ERR_OUT_OF_MEMORY);
    memcpy(rec->words.data(), blob.data, size);

    const uint8_t* data = reinterpret_cast<const uint8_t*>(rec->words.data());
    Header h;
    if (!map_blob(data, size, &rec->view, &h)) return fail(AGES_ERR_CORRUPT_DATA);
    if (h.magic != kMagic) return fail(AGES_ERR_CORRUPT_DATA);
    if (h.version != kVersion) return fail(AGES_ERR_VERSION);
    if (h.crc != crc32(data + sizeof(Header), size - sizeof(Header))) return fail(AGES_ERR_CORRUPT_DATA);
    if (validate(rec->view, rec->view.fov_axis)) return fail(AGES_ERR_CORRUPT_DATA);
    if (!rec->hashes.resize(rec->view.rig_count)) return fail(AGES_ERR_OUT_OF_MEMORY);
    for (uint32_t i = 0; i < rec->view.rig_count; ++i) rec->hashes[i] = layout_hash(rec->view, rec->view.rigs[i]);
    rec->view.rig_layout_hashes = rec->hashes.data();

    for (uint32_t i = 0; i < ctx->sets.size(); ++i) {
        if (ctx->sets[i]->asset_id != asset_id) continue;
        ctx->host.destroy(ctx->sets[i]);
        ctx->sets[i] = rec;
        return AGES_OK;
    }
    return ctx->sets.push(rec) ? AGES_OK : fail(AGES_ERR_OUT_OF_MEMORY);
}

ages_result AGES_CALL asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (ctx->in_frame) return AGES_CAMERA_ERR_FRAME_ORDER;
    for (uint32_t i = 0; i < ctx->sets.size(); ++i) {
        if (ctx->sets[i]->asset_id != asset_id) continue;
        ctx->host.destroy(ctx->sets[i]);
        ctx->sets.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

} // namespace camera
} // namespace ages
