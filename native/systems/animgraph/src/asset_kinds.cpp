// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Opening, validating and attaching blend profile, blend space and montage blobs.
// Blobs are untrusted: every count, offset and index is checked here, once.
#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/math.hpp"
#include "media_blob.hpp"

namespace ages {
namespace animgraph {
namespace {

template <class H>
const H* open_header(const void* blob, uint64_t size)
{
    return anim::asset_array<H>(blob, size, sizeof(ages_asset_header), 1);
}

bool positive(float x) { return anim::finitef(x) && x > 0.0f; }
bool non_negative(float x) { return anim::finitef(x) && x >= 0.0f; }

bool clip_matches(const anim::Registry& registry, ages_asset_id clip, uint64_t skeleton_hash)
{
    anim::ClipView view;
    return registry.clip(clip, &view) && view.skeleton_hash == skeleton_hash;
}

ages_result validate_profile(void*, const anim::Registry&, const void* blob, uint64_t size)
{
    ProfileView v;
    return profile_open(blob, size, &v) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result validate_space(void*, const anim::Registry& registry, const void* blob, uint64_t size)
{
    SpaceView v;
    if (!space_open(blob, size, &v)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.h->sample_count; ++i)
        if (!clip_matches(registry, v.samples[i].clip, v.h->skeleton_hash)) return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

ages_result validate_montage(void*, const anim::Registry& registry, const void* blob, uint64_t size)
{
    MontageView v;
    if (!montage_open(blob, size, &v)) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.h->segment_count; ++i)
        if (!clip_matches(registry, v.segments[i].clip, v.h->skeleton_hash)) return AGES_ERR_NOT_FOUND;
    const ages_asset_id profiles[2] = {v.h->blend_in_profile, v.h->blend_out_profile};
    for (ages_asset_id id : profiles) {
        const anim::Asset* a = id ? registry.find(id) : nullptr;
        if (id && (!a || a->magic != AGES_ASSET_BLEND_PROFILE)) return AGES_ERR_NOT_FOUND;
    }
    return AGES_OK;
}

struct Attached {
    Host host;
    uint32_t magic;
    union {
        ProfileView profile;
        SpaceView space;
        MontageView montage;
    };
};

void detach(void*, void* attachment)
{
    Attached* a = static_cast<Attached*>(attachment);
    const Host host = a->host;
    host.free(a);
}

const Attached* attached(const anim::Registry& registry, ages_asset_id id, uint32_t magic)
{
    const anim::Asset* a = registry.find(id);
    return a && a->magic == magic ? static_cast<const Attached*>(a->attachment) : nullptr;
}

}  // namespace

bool profile_open(const void* blob, uint64_t size, ProfileView* out)
{
    const ProfileHeader* h = open_header<ProfileHeader>(blob, size);
    if (!h || h->entry_count > AGES_ANIM_MAX_BONES || h->mode < AGES_BLEND_PROFILE_TIME ||
        h->mode > AGES_BLEND_PROFILE_WEIGHT)
        return false;
    ProfileView v = {h, anim::asset_array<int32_t>(blob, size, h->bones_at, h->entry_count),
                     anim::asset_array<float>(blob, size, h->factors_at, h->entry_count)};
    if (!v.bones || !v.factors) return false;
    for (uint32_t i = 0; i < h->entry_count; ++i)
        if (v.bones[i] < 0 || uint32_t(v.bones[i]) >= AGES_ANIM_MAX_BONES || !positive(v.factors[i]))
            return false;
    *out = v;
    return true;
}

bool space_open(const void* blob, uint64_t size, SpaceView* out)
{
    const SpaceHeader* h = open_header<SpaceHeader>(blob, size);
    if (!h || h->dimensions < 1 || h->dimensions > 2 || h->sample_count == 0 ||
        h->sample_count > AGES_ANIMGRAPH_MAX_BLEND_SAMPLES || h->element_count == 0 ||
        h->element_count > 4 * AGES_ANIMGRAPH_MAX_BLEND_SAMPLES || !non_negative(h->weight_speed))
        return false;
    const ages_blend_axis* axes[2] = {&h->axis_x, &h->axis_y};
    for (uint32_t i = 0; i < h->dimensions; ++i)
        if (!anim::finitef(axes[i]->min_value) || !anim::finitef(axes[i]->max_value) ||
            !(axes[i]->max_value > axes[i]->min_value) || !non_negative(axes[i]->smoothing_time))
            return false;
    SpaceView v = {h, anim::asset_array<ages_blend_sample>(blob, size, h->samples_at, h->sample_count),
                   anim::asset_array<SpaceElement>(blob, size, h->elements_at, h->element_count)};
    if (!v.samples || !v.elements) return false;
    for (uint32_t i = 0; i < h->sample_count; ++i)
        if (!anim::finitef(v.samples[i].x) || !anim::finitef(v.samples[i].y) || !positive(v.samples[i].rate))
            return false;
    for (uint32_t i = 0; i < h->element_count; ++i)
        for (uint32_t k = 0; k < 3; ++k)
            if (v.elements[i].v[k] >= h->sample_count) return false;
    *out = v;
    return true;
}

bool montage_open(const void* blob, uint64_t size, MontageView* out)
{
    const MontageHeader* h = open_header<MontageHeader>(blob, size);
    if (!h || h->slot_track_count == 0 || h->slot_track_count > AGES_ANIMGRAPH_MAX_SLOT_TRACKS ||
        h->segment_count == 0 || h->segment_count > 1024 || h->section_count == 0 ||
        h->section_count > AGES_ANIMGRAPH_MAX_SECTIONS || h->event_count > 4096 || !positive(h->duration) ||
        !non_negative(h->blend_in_time) || !non_negative(h->blend_out_time) ||
        !anim::finitef(h->blend_out_trigger_time))
        return false;
    MontageView v = {h, anim::asset_array<uint32_t>(blob, size, h->slots_at, h->slot_track_count),
                     anim::asset_array<ages_montage_segment>(blob, size, h->segments_at, h->segment_count),
                     anim::asset_array<ages_montage_section>(blob, size, h->sections_at, h->section_count),
                     anim::asset_array<ages_clip_event>(blob, size, h->events_at, h->event_count)};
    if (!v.slots || !v.segments || !v.sections || !v.events) return false;
    for (uint32_t i = 0; i < h->segment_count; ++i) {
        const ages_montage_segment& s = v.segments[i];
        if (s.slot_track >= h->slot_track_count || s.loop_count == 0 || !non_negative(s.start_time) ||
            !non_negative(s.clip_start) || !anim::finitef(s.clip_end) || !(s.clip_end > s.clip_start) ||
            !positive(s.rate))
            return false;
    }
    for (uint32_t i = 0; i < h->section_count; ++i) {
        const ages_montage_section& s = v.sections[i];
        const float previous = i ? v.sections[i - 1].start_time : 0.0f;
        if (!anim::finitef(s.start_time) || (i == 0 && s.start_time != 0.0f) || s.start_time < previous ||
            !(s.start_time < h->duration) || s.next_section < -1 || s.next_section >= int32_t(h->section_count))
            return false;
    }
    *out = v;
    return true;
}

bool add_asset_kinds(anim::Registry& registry)
{
    return registry.add_kind(AGES_ASSET_BLEND_PROFILE, AGES_ANIMGRAPH_BLOB_VERSION, validate_profile, nullptr) &&
           registry.add_kind(AGES_ASSET_BLEND_SPACE, AGES_ANIMGRAPH_BLOB_VERSION, validate_space, nullptr) &&
           registry.add_kind(AGES_ASSET_MONTAGE, AGES_ANIMGRAPH_BLOB_VERSION, validate_montage, nullptr);
}

bool prepare_asset(Host host, anim::Registry& registry, ages_asset_id asset)
{
    const anim::Asset* a = registry.find(asset);
    if (!a) return false;
    Attached* out = host.alloc<Attached>(1, AGES_MEM_ASSET);
    if (!out) return false;
    out->host = host;
    out->magic = a->magic;
    bool ok = false;
    if (a->magic == AGES_ASSET_BLEND_PROFILE) ok = profile_open(a->blob, a->size, &out->profile);
    if (a->magic == AGES_ASSET_BLEND_SPACE) ok = space_open(a->blob, a->size, &out->space);
    if (a->magic == AGES_ASSET_MONTAGE) ok = montage_open(a->blob, a->size, &out->montage);
    if (ok && registry.attach(asset, out, detach, nullptr)) return true;
    host.free(out);
    return false;
}

const ProfileView* find_profile(const anim::Registry& registry, ages_asset_id id)
{
    const Attached* a = attached(registry, id, AGES_ASSET_BLEND_PROFILE);
    return a ? &a->profile : nullptr;
}
const SpaceView* find_space(const anim::Registry& registry, ages_asset_id id)
{
    const Attached* a = attached(registry, id, AGES_ASSET_BLEND_SPACE);
    return a ? &a->space : nullptr;
}
const MontageView* find_montage(const anim::Registry& registry, ages_asset_id id)
{
    const Attached* a = attached(registry, id, AGES_ASSET_MONTAGE);
    return a ? &a->montage : nullptr;
}

uint64_t asset_skeleton_hash(const anim::Registry& registry, ages_asset_id asset)
{
    if (const ProfileView* p = find_profile(registry, asset)) return p->h->skeleton_hash;
    if (const SpaceView* s = find_space(registry, asset)) return s->h->skeleton_hash;
    if (const MontageView* m = find_montage(registry, asset)) return m->h->skeleton_hash;
    return 0;
}

uint32_t asset_references(const anim::Registry& registry, ages_asset_id asset, ages_asset_id* out,
                          uint32_t capacity)
{
    uint32_t n = 0;
    auto add = [&](ages_asset_id id) {
        if (!id) return;
        for (uint32_t i = 0; i < n && i < capacity; ++i)
            if (out[i] == id) return;
        if (n < capacity) out[n] = id;
        ++n;
    };
    if (const SpaceView* s = find_space(registry, asset))
        for (uint32_t i = 0; i < s->h->sample_count; ++i) add(s->samples[i].clip);
    if (const MontageView* m = find_montage(registry, asset)) {
        for (uint32_t i = 0; i < m->h->segment_count; ++i) add(m->segments[i].clip);
        add(m->h->blend_in_profile);
        add(m->h->blend_out_profile);
    }
    return n;
}

}  // namespace animgraph
}  // namespace ages
