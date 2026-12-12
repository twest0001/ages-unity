// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Evaluation: which sections cover a time, and the blend of each output slot.
// Everything here is read-only on the library's state, so RANGE calls over
// different players run concurrently. No allocation.
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

bool covers(const ages_cine_section_desc& s, double t)
{
    return ((s.flags & AGES_CINE_SECTION_NO_START) || t >= s.start_tick) &&
           ((s.flags & AGES_CINE_SECTION_NO_END) || t < s.end_tick);
}

// On a track with exclusive rows only the highest-order section in range plays.
bool wins_row(const Asset& asset, uint32_t track, uint32_t section, double t)
{
    const ages_cine_track_desc& tr = asset.view.tracks[track];
    if (!(tr.flags & AGES_CINE_TRACK_EXCLUSIVE_ROWS)) return true;
    const int32_t order = asset.view.sections[section].order;
    for (uint32_t i = tr.first_section; i < tr.first_section + tr.section_count; ++i) {
        const ages_cine_section_desc& o = asset.view.sections[i];
        if (i == section || (o.flags & AGES_CINE_SECTION_INACTIVE) || !covers(o, t)) continue;
        if (o.order > order || (o.order == order && i > section)) return false;
    }
    return true;
}

// Evaluate channel `index` of `asset` at local time t.
bool channel_value(const Asset& asset, uint32_t index, double t, double* out)
{
    const ages_cine_channel_desc& c = asset.view.channels[index];
    if (c.kind == AGES_CINE_CHANNEL_STEPPED)
        return ages_cine_epic_stepped_eval(&c, asset.view.keys, t, out) != 0;
    return ages_cine_epic_curve_eval(&c, asset.view.keys, asset.view.head->tick_rate, t, out) != 0;
}

struct Active {
    double local;
    float ease;    // own ease x enclosing sequence sections
    float weight;  // ease x weight channel
};

bool active_at(const Linked& l, const FlatSection& f, double time, Active* out)
{
    float chain = 1.0f;
    if (!section_time(l, f, time, &out->local, &chain)) return false;
    const ages_cine_section_desc& s = f.section_desc();
    out->ease = chain * ages_cine_epic_section_ease(&s, out->local);
    double w = 1.0;
    if (s.weight_channel >= 0 && !channel_value(*f.asset, uint32_t(s.weight_channel), out->local, &w)) w = 1.0;
    out->weight = out->ease * float(w);
    return true;
}

// How a stepped track combines overlapping sections (UE MovieScene blender rules):
// bool, visibility and activation OR; integers blend by weight, truncated;
// byte, enum and name steps to the highest order.
enum class Discrete { None, Bool, Integer, Step };

Discrete discrete_kind(int32_t type)
{
    switch (type) {
    case AGES_CINE_TRACK_BOOL:
    case AGES_CINE_TRACK_VISIBILITY:
    case AGES_CINE_TRACK_ACTIVATION: return Discrete::Bool;
    case AGES_CINE_TRACK_INTEGER: return Discrete::Integer;
    case AGES_CINE_TRACK_BYTE:
    case AGES_CINE_TRACK_NAME: return Discrete::Step;
    default: return Discrete::None;
    }
}

// The highest bias among the sections of `slot` that cover `time` (rule 4).
bool top_bias(const Linked& l, uint32_t slot, double time, int32_t* out)
{
    const SlotRange& r = l.ranges[slot];
    bool any = false;
    for (uint32_t i = r.first; i < r.first + r.count; ++i) {
        const FlatSection& f = l.sections[l.slot_sections[i]];
        double local;
        float chain;
        if (!section_time(l, f, time, &local, &chain)) continue;
        if (!any || f.bias > *out) *out = f.bias;
        any = true;
    }
    return any;
}

ages_cine_sample make_sample(const FlatSection& f, const Active& a)
{
    const ages_cine_section_desc& s = f.section_desc();
    const ages_cine_track_desc& t = f.track_desc();
    const ages_cine_clip_desc& clip = f.asset->view.clips[s.payload];
    const BlobHead& head = *f.asset->view.head;
    const int32_t start = (s.flags & AGES_CINE_SECTION_NO_START) ? head.start_tick : s.start_tick;
    const int32_t end = (s.flags & AGES_CINE_SECTION_NO_END) ? head.end_tick : s.end_tick;
    ages_cine_sample out = {};
    out.clip_id = clip.clip_id;
    out.slot_id = clip.slot_id;
    out.layer_mask_id = t.layer_mask_id;
    out.time_seconds = float(ages_cine_epic_clip_time(&clip, start, end, head.tick_rate, a.local));
    out.weight = a.weight;
    out.rate = clip.play_rate;
    out.order = t.order;
    if ((t.flags & AGES_CINE_TRACK_ADDITIVE_LAYER) || s.blend == AGES_CINE_BLEND_ADDITIVE)
        out.flags |= AGES_CINE_SAMPLE_ADDITIVE;
    if (t.type == AGES_CINE_TRACK_AUDIO && s.channel_count == 2) {
        double v = 1.0, rate = 1.0;
        if (channel_value(*f.asset, s.first_channel, a.local, &v)) out.weight *= float(v);
        if (channel_value(*f.asset, s.first_channel + 1, a.local, &rate)) out.rate *= float(rate);
    }
    return out;
}

uint32_t write_samples(const Linked& l, uint32_t slot, double time, ages_cine_sample* out)
{
    int32_t bias = 0;
    if (!top_bias(l, slot, time, &bias)) return 0;
    const SlotRange& r = l.ranges[slot];
    uint32_t n = 0;
    for (uint32_t i = r.first; i < r.first + r.count && n < AGES_CINE_MAX_SAMPLES; ++i) {
        const FlatSection& f = l.sections[l.slot_sections[i]];
        Active a;
        if (f.bias != bias || !active_at(l, f, time, &a)) continue;
        const ages_cine_sample s = make_sample(f, a);
        if (s.weight > 0.0f) out[n++] = s;
    }
    return n;
}

// The highest-order cut wins; while it eases in, the one below it fills the rest.
uint32_t write_camera(const Linked& l, uint32_t slot, double time, ages_cine_sample* out)
{
    int32_t bias = 0;
    if (!top_bias(l, slot, time, &bias)) return 0;
    const SlotRange& r = l.ranges[slot];
    const FlatSection* top = nullptr;
    const FlatSection* under = nullptr;
    float top_weight = 0.0f;
    for (uint32_t i = r.first; i < r.first + r.count; ++i) {
        const FlatSection& f = l.sections[l.slot_sections[i]];
        Active a;
        if (f.bias != bias || !active_at(l, f, time, &a)) continue;
        // Later entries win ties, as in flat order.
        if (!top || f.section_desc().order >= top->section_desc().order) {
            under = top;
            top = &f;
            top_weight = a.weight;
        } else if (!under || f.section_desc().order >= under->section_desc().order) {
            under = &f;
        }
    }
    if (!top) return 0;
    const float w = top_weight < 0.0f ? 0.0f : top_weight > 1.0f ? 1.0f : top_weight;
    uint32_t n = 0;
    if (under && w < 1.0f) {
        out[n] = {};
        out[n].clip_id = uint32_t(under->camera);
        out[n].weight = 1.0f - w;
        ++n;
    }
    out[n] = {};
    out[n].clip_id = uint32_t(top->camera);
    out[n].weight = w;
    return n + 1;
}

}  // namespace

double ticks_per_second(ages_cine_rate rate) { return double(rate.num) / double(rate.den); }

bool section_time(const Linked& l, const FlatSection& f, double time, double* out_local, float* out_chain_weight)
{
    uint32_t chain[AGES_CINE_MAX_DEPTH];
    uint32_t n = 0;
    for (int32_t i = f.level; i >= 0 && n < AGES_CINE_MAX_DEPTH; i = l.levels[uint32_t(i)].parent)
        chain[n++] = uint32_t(i);
    double t = time;
    float weight = 1.0f;
    while (n > 0) {
        const Level& level = l.levels[chain[--n]];
        const ages_cine_section_desc& s = level.outer->view.sections[level.section];
        if (!covers(s, t) || !wins_row(*level.outer, level.track, level.section, t)) return false;
        weight *= ages_cine_epic_section_ease(&s, t);
        int32_t loop = 0;
        t = ages_cine_epic_inner_time(&level.transform, t, &loop);
        // The inner sequence only exists inside its playback range.
        if (t < level.transform.inner_start + level.transform.start_offset || t >= level.transform.inner_end)
            return false;
    }
    if (!covers(f.section_desc(), t) || !wins_row(*f.asset, f.track, f.section, t)) return false;
    *out_local = t;
    *out_chain_weight = weight;
    return true;
}

bool evaluate_value_slot(const Linked& l, const Player& p, uint32_t slot, double time, double* out_values)
{
    const ages_cine_slot_desc& desc = l.slots[slot];
    const uint32_t count = desc.component_count;
    const SlotRange& r = l.ranges[slot];

    ages_cine_epic_accum accum[AGES_CINE_MAX_COMPONENTS] = {};
    ages_cine_epic_override overrides[AGES_CINE_MAX_COMPONENTS][kMaxOverrides];
    uint32_t n_over[AGES_CINE_MAX_COMPONENTS] = {};
    uint32_t n_accum[AGES_CINE_MAX_COMPONENTS] = {};
    double fallback[AGES_CINE_MAX_COMPONENTS] = {};
    bool has_fallback[AGES_CINE_MAX_COMPONENTS] = {};
    double picked[AGES_CINE_MAX_COMPONENTS] = {};
    int32_t picked_order[AGES_CINE_MAX_COMPONENTS] = {};
    bool has_picked[AGES_CINE_MAX_COMPONENTS] = {};
    const Discrete kind = discrete_kind(desc.track_type);

    int32_t bias = 0;
    const bool any = top_bias(l, slot, time, &bias);
    for (uint32_t i = r.first; any && i < r.first + r.count; ++i) {
        const FlatSection& f = l.sections[l.slot_sections[i]];
        Active a;
        if (f.bias != bias || !active_at(l, f, time, &a)) continue;
        const ages_cine_section_desc& s = f.section_desc();
        for (uint32_t c = 0; c < count; ++c) {
            double value = 1.0;  // activation has no channel: in range means on
            if (s.channel_count) {
                if (c >= s.channel_count) continue;
                const ages_cine_channel_desc& ch = f.asset->view.channels[s.first_channel + c];
                if (!has_fallback[c] && (ch.flags & AGES_CINE_CHANNEL_HAS_DEFAULT)) {
                    fallback[c] = ch.default_value;
                    has_fallback[c] = true;
                }
                if (!channel_value(*f.asset, s.first_channel + c, a.local, &value)) continue;
            }
            if (kind == Discrete::Bool) {
                picked[c] = ages_cine_epic_bool_or(has_picked[c] ? picked[c] : 0.0, value);
                has_picked[c] = true;
                continue;
            }
            if (kind == Discrete::Step) {
                if (ages_cine_epic_step_pick(has_picked[c], picked_order[c], s.order, a.weight)) {
                    picked[c] = value;
                    picked_order[c] = s.order;
                    has_picked[c] = true;
                }
                continue;
            }
            if (s.blend == AGES_CINE_BLEND_OVERRIDE) {
                if (n_over[c] >= kMaxOverrides) continue;
                uint32_t j = n_over[c]++;
                for (; j > 0 && overrides[c][j - 1].order > s.order; --j) overrides[c][j] = overrides[c][j - 1];
                overrides[c][j] = {value, a.weight, s.order, 0, 0};
                continue;
            }
            int32_t blend = s.blend;
            if (blend == AGES_CINE_BLEND_ADDITIVE_FROM_BASE) {
                double base = 0.0;
                const double at = (s.flags & AGES_CINE_SECTION_NO_START) ? f.asset->view.head->start_tick : s.start_tick;
                if (s.channel_count && channel_value(*f.asset, s.first_channel + c, at, &base)) value -= base;
                blend = AGES_CINE_BLEND_ADDITIVE;
            }
            if (kind == Discrete::Integer) ages_cine_epic_int_accum_add(&accum[c], blend, value, a.weight);
            else ages_cine_epic_accum_add(&accum[c], blend, value, a.weight);
            ++n_accum[c];
        }
    }

    const bool captured = slot / 64u < p.has_initial.size() && bit_get(p.has_initial.data(), slot);
    for (uint32_t c = 0; c < count; ++c) {
        const uint32_t at = desc.value_offset + c;
        const double initial = captured && at < p.initial.size() ? p.initial[at] : has_fallback[c] ? fallback[c] : 0.0;
        if (kind == Discrete::Bool || kind == Discrete::Step) {
            out_values[c] = has_picked[c] ? picked[c] : initial;
        } else if (!n_accum[c] && !n_over[c]) {
            out_values[c] = initial;
        } else {
            accum[c].override_count = n_over[c];
            out_values[c] = kind == Discrete::Integer
                                ? ages_cine_epic_int_accum_resolve(&accum[c], overrides[c], n_over[c],
                                                                   captured || has_fallback[c], initial)
                                : ages_cine_epic_accum_resolve(&accum[c], overrides[c], n_over[c],
                                                               captured || has_fallback[c], initial);
        }
    }
    return any;
}

ages_result evaluate(ages_plugin_ctx* ctx, const ages_cine_eval_batch* b, uint32_t begin, uint32_t end)
{
    if (!ctx || !b || b->size < sizeof(*b)) return AGES_ERR_INVALID_ARG;
    if (b->version != 1u) return AGES_ERR_VERSION;
    if (begin > end || end > b->count) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    if (!b->players || !b->value_base || !b->sample_base || !b->slot_base || !b->sample_counts || !b->slot_flags)
        return AGES_ERR_INVALID_ARG;

    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        const Player* p = find_player(ctx, b->players[i]);
        if (!p) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        // advance() links; a player it has not reached has nothing to write.
        const Linked* l = p->linked_asset ? p->linked_asset->linked : nullptr;
        if (!l) {
            if (first == AGES_OK) first = AGES_ERR_STATE;
            continue;
        }
        const uint32_t slots = l->slots.size();
        if (uint64_t(b->slot_base[i]) + slots > b->slot_capacity ||
            uint64_t(b->value_base[i]) + l->value_count > b->value_capacity ||
            uint64_t(b->sample_base[i]) + l->sample_count > b->sample_capacity ||
            (l->value_count && !b->values) || (l->sample_count && !b->samples)) {
            if (first == AGES_OK) first = AGES_ERR_BUFFER_TOO_SMALL;
            continue;
        }
        for (uint32_t s = 0; s < slots; ++s) {
            const ages_cine_slot_desc& desc = l->slots[s];
            uint32_t flags = 0, samples = 0;
            if (p->evaluates()) {
                if (desc.kind == AGES_CINE_SLOT_VALUE) {
                    if (evaluate_value_slot(*l, *p, s, p->time, b->values + b->value_base[i] + desc.value_offset))
                        flags = AGES_CINE_OUT_WRITTEN | AGES_CINE_OUT_ACTIVE;
                } else {
                    ages_cine_sample* out = b->samples + b->sample_base[i] + desc.sample_offset;
                    samples = desc.kind == AGES_CINE_SLOT_CAMERA_CUT ? write_camera(*l, s, p->time, out)
                                                                     : write_samples(*l, s, p->time, out);
                    if (samples) flags = AGES_CINE_OUT_WRITTEN | AGES_CINE_OUT_ACTIVE;
                }
            }
            b->slot_flags[b->slot_base[i] + s] = flags;
            b->sample_counts[b->slot_base[i] + s] = samples;
        }
    }
    return first;
}

ages_result player_sections(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_section_state* out,
                            uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const Linked* l = p->linked_asset ? p->linked_asset->linked : nullptr;
    if (!l || !p->evaluates()) return AGES_OK;
    uint32_t n = 0;
    for (uint32_t i = 0; i < l->sections.size(); ++i) {
        const FlatSection& f = l->sections[i];
        Active a;
        if (!active_at(*l, f, p->time, &a)) continue;
        if (out && n < capacity) {
            ages_cine_section_state s = {};
            s.section = i;
            s.slot = f.slot;
            s.depth = f.level < 0 ? 0 : int32_t(l->levels[uint32_t(f.level)].depth);
            s.bias = f.bias;
            s.local_tick = int32_t(floor(a.local));
            s.ease_weight = a.ease;
            s.weight = a.weight;
            s.flags = f.section_desc().flags;
            out[n] = s;
        }
        ++n;
    }
    *out_count = n;
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace cine
}  // namespace ages
