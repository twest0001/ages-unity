// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-view planning: which cards the camera wants, where they live in the
// atlas, what to capture and light, which probes to trace; then the copy into
// the host's buffers. Card sizes and atlas placement come from the port in
// epic/; the priority and budget rules here are still our own first version
// (tracks/A-native.md lists what to port over them).
#include "gi_internal.hpp"

namespace ages {
namespace gi {
namespace {

constexpr uint32_t kCutBoost = 4;
constexpr uint32_t kMaxEvictionsPerFrame = 256;

uint32_t pow2_in(uint32_t v, uint32_t lo, uint32_t hi)
{
    uint32_t p = lo;
    while (p < hi && p < v) p *= 2;
    return p;
}

uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

uint32_t float_bits(float v)  // non-negative floats order as integers
{
    uint32_t bits;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

// The oriented box of one card of one instance, camera-relative.
struct CardBox {
    ages_vec3 center, u, v, n;
};

CardBox card_box(const ages_transform& t, const ages_gi_card& card, const double camera[3])
{
    const uint32_t a = card.direction / 2;
    const float sign = (card.direction & 1) ? 1.0f : -1.0f;
    const float ext[3] = {card.extent.x, card.extent.y, card.extent.z};
    float lu[3] = {0, 0, 0}, lv[3] = {0, 0, 0}, ln[3] = {0, 0, 0};
    lu[(a + 1) % 3] = ext[(a + 1) % 3] * sign;
    lv[(a + 2) % 3] = ext[(a + 2) % 3];
    ln[a] = ext[a] * sign;
    auto world = [&t](const float l[3]) {
        return dmath::quat_rotate(t.rot, dmath::mul(t.scale, dmath::v3(l[0], l[1], l[2])));
    };
    const ages_vec3 c = dmath::transform_point(t, card.center);
    CardBox out;
    out.center = dmath::v3(float(double(c.x) - camera[0]), float(double(c.y) - camera[1]),
                           float(double(c.z) - camera[2]));
    out.u = world(lu);
    out.v = world(lv);
    out.n = world(ln);
    return out;
}

uint64_t lookup_key(uint64_t instance, uint32_t local)
{
    return (uint64_t(HandlePool::index(instance)) << 8) | local;
}

void release_entry(View& view, uint32_t slot)
{
    CardEntry& e = view.entries[slot];
    if (!e.used) return;
    view.atlas.free(e.x, e.y, e.w, e.h);
    view.lookup.erase(lookup_key(e.instance, e.local));
    e.used = 0;
    view.free_entries.push(slot);
}

// Fill view.wanted with the cards of this camera, nearest first.
bool gather_wanted(ages_plugin_ctx* ctx, View& view)
{
    const ages_gi_settings& s = view.settings;
    const float one_meter = 1.0f / ctx->host.space().meters_per_unit;
    CardResolutionParams resolution = {};
    resolution.texel_density_scale = s.card_density * one_meter;
    resolution.max_texel_density = 20.0f / one_meter;  // 0.2 texels per cm
    resolution.min_distance = 0.01f * one_meter;
    // The source caches requests from 4 texels up (CardMinResolution) and then
    // allocates at least 8; a card_min_res above 8 is the host raising that.
    resolution.min_resolution = s.card_min_res > AGES_GI_MIN_CARD_RES ? s.card_min_res : 4;
    resolution.max_resolution = s.card_max_res;
    Array<Wanted> all(ctx->host, AGES_MEM_TEMP);
    view.keys.clear();
    for (uint32_t i = 0; i < ctx->instances.size(); ++i) {
        const Instance& in = ctx->instance_data[ctx->instances.index_at(i)];
        if (in.scene != view.scene) continue;
        const uint64_t id = ctx->instances.id_at(i);
        const Mesh& mesh = ctx->mesh_data[HandlePool::index(in.mesh)];
        for (uint32_t local = 0; local < mesh.card_count; ++local) {
            const CardBox box = card_box(in.transform, mesh.cards[local], view.camera);
            // Distance from the camera (the origin) to the card's box.
            float outside_sq = 0.0f;
            const ages_vec3 axes[3] = {box.u, box.v, box.n};
            for (const ages_vec3& axis : axes) {
                const float half = dmath::length(axis);
                if (!(half > 0.0f)) continue;
                const float along = __builtin_fabsf(dmath::dot(box.center, axis)) / half;
                if (along > half) outside_sq += (along - half) * (along - half);
            }
            const float distance = dmath::sqrt(outside_sq);
            if (!(distance <= s.card_max_distance)) continue;

            Wanted w = {};
            w.instance = id;
            w.local = local;
            w.distance = distance;
            w.entry = AGES_GI_INVALID_INDEX;
            float desired = 0.0f;
            if (!card_resolution(dmath::length(box.u), dmath::length(box.v), distance, resolution, &w.w, &w.h,
                                 &desired))
                continue;
            uint32_t slot;
            if (view.lookup.find(lookup_key(id, local), &slot) && view.entries[slot].instance == id) {
                const CardEntry& e = view.entries[slot];
                // Hysteresis: keep a size until the request is clearly outside it.
                const float side = float(e.w > e.h ? e.w : e.h);
                if (desired > 0.4f * side && desired <= 1.25f * side) {
                    w.w = e.w;
                    w.h = e.h;
                }
                w.entry = slot;
            }
            if (!view.keys.push((uint64_t(float_bits(distance)) << 32) | all.size()) || !all.push(w)) return false;
        }
    }
    sort_u64(view.keys.data(), view.keys.size());
    const uint32_t n = view.keys.size() < s.max_cards ? view.keys.size() : s.max_cards;
    view.wanted.clear();
    for (uint32_t k = 0; k < n; ++k)
        if (!view.wanted.push(all[uint32_t(view.keys[k])])) return false;
    view.stats.cards_wanted = view.keys.size();
    view.stats.cards_dropped = view.keys.size() - n;
    return true;
}

// Evict the farthest card behind wanted[k] whose rectangle is certain to make
// room for w x h: one of the same size, or (for sizes within a page) a card
// holding whole pages. Evicting anything else could free nothing usable and
// make the evicted card recapture every frame.
bool evict_for(View& view, uint32_t k, uint32_t w, uint32_t h)
{
    const bool within_page = w <= AGES_GI_PAGE_SIZE && h <= AGES_GI_PAGE_SIZE;
    for (uint32_t i = view.wanted.size(); i > k + 1; --i) {
        const uint32_t slot = view.wanted[i - 1].entry;
        if (slot == AGES_GI_INVALID_INDEX) continue;
        const CardEntry& e = view.entries[slot];
        const bool block = e.w > AGES_GI_PAGE_SIZE || e.h > AGES_GI_PAGE_SIZE;
        if (!((e.w == w && e.h == h) || (within_page && block))) continue;
        release_entry(view, slot);
        // The slot may be reused at once: forget it here.
        view.wanted[i - 1].entry = AGES_GI_INVALID_INDEX;
        return true;
    }
    return false;
}

bool place_cards(View& view)
{
    for (uint32_t k = 0; k < view.wanted.size(); ++k) {
        const uint32_t slot = view.wanted[k].entry;
        if (slot != AGES_GI_INVALID_INDEX) view.entries[slot].wanted_frame = view.frame;
    }
    for (uint32_t i = 0; i < view.entries.size(); ++i)
        if (view.entries[i].used && view.entries[i].wanted_frame != view.frame) release_entry(view, i);

    uint32_t evictions = 0;
    for (uint32_t k = 0; k < view.wanted.size(); ++k) {
        const Wanted w = view.wanted[k];
        if (w.entry != AGES_GI_INVALID_INDEX) {
            CardEntry& e = view.entries[w.entry];
            e.distance = w.distance;
            uint32_t x, y;
            // Resize only when the new rectangle fits; otherwise keep the old one.
            if ((w.w != e.w || w.h != e.h) && view.atlas.alloc(w.w, w.h, &x, &y)) {
                view.atlas.free(e.x, e.y, e.w, e.h);
                e.x = x;
                e.y = y;
                e.w = w.w;
                e.h = w.h;
                e.captured_frame = e.first_captured = 0;
                e.direct_frame = e.indirect_frame = 0;
            }
            continue;
        }
        uint32_t cw = w.w, ch = w.h, x = 0, y = 0;
        bool placed = view.atlas.alloc(cw, ch, &x, &y);
        while (!placed) {
            if (evictions < kMaxEvictionsPerFrame && evict_for(view, k, cw, ch)) {
                ++evictions;
            } else if (cw > AGES_GI_MIN_CARD_RES || ch > AGES_GI_MIN_CARD_RES) {
                if (cw >= ch) cw /= 2;
                else ch /= 2;
            } else {
                break;
            }
            placed = view.atlas.alloc(cw, ch, &x, &y);
        }
        if (!placed) {
            ++view.stats.cards_dropped;
            continue;
        }
        uint32_t slot;
        if (!view.free_entries.empty()) {
            slot = view.free_entries.back();
            view.free_entries.pop();
        } else if (view.entries.size() < view.settings.max_cards) {
            slot = view.entries.size();
            if (!view.entries.resize(slot + 1)) return false;
        } else {
            view.atlas.free(x, y, cw, ch);
            ++view.stats.cards_dropped;
            continue;
        }
        CardEntry& e = view.entries[slot];
        memset(&e, 0, sizeof(e));
        e.instance = w.instance;
        e.local = w.local;
        e.used = 1;
        e.x = x;
        e.y = y;
        e.w = cw;
        e.h = ch;
        e.wanted_frame = view.frame;
        e.distance = w.distance;
        view.wanted[k].entry = slot;
        if (!view.lookup.set(lookup_key(w.instance, w.local), slot)) return false;
    }
    return true;
}

bool plan_captures(ages_plugin_ctx* ctx, View& view, uint32_t boost)
{
    view.keys.clear();
    view.captures.clear();
    for (uint32_t i = 0; i < view.entries.size(); ++i) {
        CardEntry& e = view.entries[i];
        if (!e.used) continue;
        const Instance& in = ctx->instance_data[HandlePool::index(e.instance)];
        if (e.light_revision != in.light_revision) {
            e.light_revision = in.light_revision;
            e.direct_frame = e.indirect_frame = 0;
        }
        if (e.captured_frame == 0 || e.capture_revision != in.capture_revision)
            if (!view.keys.push((uint64_t(float_bits(e.distance)) << 32) | i)) return false;
    }
    sort_u64(view.keys.data(), view.keys.size());
    const uint64_t texel_budget = uint64_t(view.settings.capture_texels_per_frame) * boost;
    const uint64_t card_budget = uint64_t(view.settings.captures_per_frame) * boost;
    uint64_t texels = 0;
    for (uint32_t k = 0; k < view.keys.size() && view.captures.size() < card_budget; ++k) {
        const uint32_t slot = uint32_t(view.keys[k]);
        CardEntry& e = view.entries[slot];
        texels += uint64_t(e.w) * e.h;
        if (texels > texel_budget && view.captures.size()) break;
        ages_gi_capture_request request = {};
        request.instance.id = e.instance;
        request.card_index = slot;
        request.flags = e.first_captured ? 0 : AGES_GI_CAPTURE_NEW;
        if (!view.captures.push(request)) return false;
        e.captured_frame = view.frame;
        e.capture_revision = ctx->instance_data[HandlePool::index(e.instance)].capture_revision;
        if (!e.first_captured) e.first_captured = view.frame;
    }

    // Refresh the cards captured longest ago, keeping their lighting history.
    view.keys.clear();
    for (uint32_t i = 0; i < view.entries.size(); ++i) {
        const CardEntry& e = view.entries[i];
        if (!e.used || !e.captured_frame || e.captured_frame >= view.frame) continue;
        if (e.capture_revision != ctx->instance_data[HandlePool::index(e.instance)].capture_revision) continue;
        if (!view.keys.push((uint64_t(e.captured_frame) << 32) | i)) return false;
    }
    sort_u64(view.keys.data(), view.keys.size());
    CaptureRefreshBudget refresh(card_budget, texel_budget, view.captures.size());
    for (uint32_t k = 0; k < view.keys.size(); ++k) {
        const uint32_t slot = uint32_t(view.keys[k]);
        CardEntry& e = view.entries[slot];
        if (!refresh.take(uint64_t(e.w) * e.h)) break;
        ages_gi_capture_request request = {};
        request.instance.id = e.instance;
        request.card_index = slot;
        if (!view.captures.push(request)) return false;
        e.captured_frame = view.frame;
    }
    return true;
}

// One lighting list: never-lit cards first, then by age weighted down with distance.
bool plan_lighting(ages_plugin_ctx* ctx, View& view, uint32_t CardEntry::*lit_frame, uint32_t budget,
                   Array<uint32_t>& out)
{
    const float meters = ctx->host.space().meters_per_unit;
    view.keys.clear();
    out.clear();
    for (uint32_t i = 0; i < view.entries.size(); ++i) {
        const CardEntry& e = view.entries[i];
        if (!e.used || !e.first_captured || e.first_captured >= view.frame) continue;
        float d = e.distance * meters;
        if (!(d < 1.0e6f)) d = 1.0e6f;
        uint32_t score;
        if (e.*lit_frame == 0) {
            score = 0xFFFFFFFFu - uint32_t(d * 16.0f);
        } else {
            float v = float(view.frame - e.*lit_frame) * 256.0f / (1.0f + d * 0.125f);
            score = v < 2.0e9f ? uint32_t(v) : 2000000000u;
        }
        if (!view.keys.push((uint64_t(~score) << 32) | i)) return false;
    }
    sort_u64(view.keys.data(), view.keys.size());
    uint64_t texels = 0;
    for (uint32_t k = 0; k < view.keys.size(); ++k) {
        const uint32_t slot = uint32_t(view.keys[k]);
        CardEntry& e = view.entries[slot];
        texels += uint64_t(e.w) * e.h;
        if (texels > budget && out.size()) break;
        if (!out.push(slot)) return false;
        e.*lit_frame = view.frame;
    }
    return true;
}

void request_probes(ages_plugin_ctx* ctx, View& view, const ages_cview* points)
{
    if (points) {
        for (uint64_t i = 0; i < points->count; ++i) {
            ages_vec3 p;
            memcpy(&p, static_cast<const uint8_t*>(points->data) + i * points->stride, sizeof(p));
            if (!finite(p)) continue;
            const double position[3] = {p.x, p.y, p.z};
            view.radiance.request(position);
        }
        return;
    }
    // No points from the host: sample just in front of the placed cards, nearest first.
    const float cell = view.radiance.cell_size(0);
    uint64_t left = uint64_t(view.settings.max_probes) * 2;
    for (uint32_t k = 0; k < view.wanted.size() && left; ++k) {
        const Wanted& w = view.wanted[k];
        if (w.entry == AGES_GI_INVALID_INDEX || !view.entries[w.entry].used) continue;
        const Instance& in = ctx->instance_data[HandlePool::index(w.instance)];
        const Mesh& mesh = ctx->mesh_data[HandlePool::index(in.mesh)];
        const CardBox box = card_box(in.transform, mesh.cards[w.local], view.camera);
        const float depth = dmath::length(box.n);
        const ages_vec3 normal = dmath::normalize(box.n);
        const ages_vec3 front = dmath::add(box.center, dmath::scale(normal, depth + 0.5f * cell));
        const float lu = 2.0f * dmath::length(box.u) / cell, lv = 2.0f * dmath::length(box.v) / cell;
        const uint32_t nu = lu < 4.0f ? 1 + uint32_t(lu) : 5, nv = lv < 4.0f ? 1 + uint32_t(lv) : 5;
        for (uint32_t i = 0; i < nu && left; ++i) {
            for (uint32_t j = 0; j < nv && left; ++j, --left) {
                const float su = (float(i) + 0.5f) / float(nu) * 2.0f - 1.0f;
                const float sv = (float(j) + 0.5f) / float(nv) * 2.0f - 1.0f;
                const ages_vec3 p =
                    dmath::add(front, dmath::add(dmath::scale(box.u, su), dmath::scale(box.v, sv)));
                const double position[3] = {view.camera[0] + p.x, view.camera[1] + p.y, view.camera[2] + p.z};
                view.radiance.request(position);
            }
        }
    }
}

bool build_card_table(ages_plugin_ctx* ctx, View& view)
{
    if (!view.gpu_cards.resize(view.entries.size())) return false;
    view.stats.cards_allocated = view.stats.cards_captured = 0;
    for (uint32_t i = 0; i < view.entries.size(); ++i) {
        ages_gi_gpu_card& out = view.gpu_cards[i];
        memset(&out, 0, sizeof(out));
        const CardEntry& e = view.entries[i];
        if (!e.used) continue;
        const Instance& in = ctx->instance_data[HandlePool::index(e.instance)];
        const Mesh& mesh = ctx->mesh_data[HandlePool::index(in.mesh)];
        const CardBox box = card_box(in.transform, mesh.cards[e.local], view.camera);
        out.center = box.center;
        out.axis_x = box.u;
        out.axis_y = box.v;
        out.axis_z = box.n;
        out.atlas_xy = e.x | (e.y << 16);
        out.atlas_size = e.w | (e.h << 16);
        out.flags = AGES_GI_CARD_VALID;
        if (e.first_captured && e.first_captured < view.frame) {
            out.flags |= AGES_GI_CARD_CAPTURED;
            ++view.stats.cards_captured;
        }
        if (in.flags & AGES_GI_INSTANCE_TWO_SIDED) out.flags |= AGES_GI_CARD_TWO_SIDED;
        out.instance_slot = HandlePool::index(e.instance);
        ++view.stats.cards_allocated;
    }
    return true;
}

bool view_fits(const ages_view& v, uint64_t count, uint32_t element)
{
    return count == 0 || (v.data && v.count >= count && v.stride >= element);
}

template <class T>
void copy_out(const ages_view& v, const T* src, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        memcpy(static_cast<uint8_t*>(v.data) + uint64_t(i) * v.stride, &src[i], sizeof(T));
}

}  // namespace

void default_settings_for(const ages_space& space, ages_gi_settings* out)
{
    const float one_meter = 1.0f / space.meters_per_unit;
    ages_gi_settings s = {};
    s.size = sizeof(s);
    s.version = AGES_GI_SETTINGS_VERSION;
    s.atlas_width = s.atlas_height = 4096;
    s.max_cards = 8192;
    s.card_min_res = AGES_GI_MIN_CARD_RES;
    s.card_max_res = AGES_GI_MAX_CARD_RES;
    s.captures_per_frame = 64;
    s.capture_texels_per_frame = 512 * 512;
    s.direct_texels_per_frame = 1024 * 1024;
    s.indirect_texels_per_frame = 512 * 512;
    s.clipmap_count = 4;
    s.grid_resolution = 32;
    s.max_probes = 4096;
    s.probe_traces_per_frame = 256;
    s.probe_resolution = 16;
    s.probe_keep_frames = 64;
    s.card_max_distance = 200.0f * one_meter;
    s.card_density = 100.0f * space.meters_per_unit;  // 100 texels per metre at 1 m
    s.probe_cell_size = one_meter;
    *out = s;
}

ages_result accept_settings(const ages_gi_settings* in, ages_gi_settings* out)
{
    if (!in || in->size < sizeof(*in)) return AGES_ERR_INVALID_ARG;
    if (in->version != AGES_GI_SETTINGS_VERSION) return AGES_ERR_VERSION;
    ages_gi_settings s = *in;
    s.size = sizeof(s);
    if (!finite(s.card_max_distance) || !finite(s.card_density) || !finite(s.probe_cell_size) ||
        !(s.card_max_distance > 0.0f) || !(s.card_density > 0.0f) || !(s.probe_cell_size > 0.0f))
        return AGES_ERR_INVALID_ARG;
    s.atlas_width = clamp_u32(s.atlas_width, AGES_GI_PAGE_SIZE, AGES_GI_MAX_ATLAS_SIZE) / AGES_GI_PAGE_SIZE *
                    AGES_GI_PAGE_SIZE;
    s.atlas_height = clamp_u32(s.atlas_height, AGES_GI_PAGE_SIZE, AGES_GI_MAX_ATLAS_SIZE) / AGES_GI_PAGE_SIZE *
                     AGES_GI_PAGE_SIZE;
    s.max_cards = clamp_u32(s.max_cards, 1, AGES_GI_MAX_CARDS);
    s.card_min_res = pow2_in(s.card_min_res, AGES_GI_MIN_CARD_RES, AGES_GI_MAX_CARD_RES);
    s.card_max_res = pow2_in(s.card_max_res, s.card_min_res, AGES_GI_MAX_CARD_RES);
    s.captures_per_frame = clamp_u32(s.captures_per_frame, 1, 4096);
    s.clipmap_count = clamp_u32(s.clipmap_count, 1, AGES_GI_MAX_CLIPMAPS);
    s.grid_resolution = clamp_u32(s.grid_resolution, 4, AGES_GI_MAX_GRID_RES) & ~1u;
    s.max_probes = clamp_u32(s.max_probes, 1, AGES_GI_MAX_PROBES);
    s.probe_traces_per_frame = clamp_u32(s.probe_traces_per_frame, 1, s.max_probes);
    s.probe_resolution = clamp_u32(s.probe_resolution, 4, 64);
    s.probe_keep_frames = clamp_u32(s.probe_keep_frames, 1, 65535);
    *out = s;
    return AGES_OK;
}

ages_result create_view(ages_plugin_ctx* ctx, uint64_t scene, const ages_gi_settings& settings, View** out)
{
    const Host host = ctx->host;
    View* v = host.create<View>();
    if (!v) return AGES_ERR_OUT_OF_MEMORY;
    v->scene = scene;
    v->settings = settings;
    v->lookup.init(host);
    v->entries.init(host);
    v->free_entries.init(host);
    v->gpu_cards.init(host);
    v->captures.init(host);
    v->direct.init(host);
    v->indirect.init(host);
    v->traces.init(host);
    v->wanted.init(host);
    v->keys.init(host);
    // free_entries is reserved up front so releasing an entry cannot fail.
    if (!v->atlas.init(host, settings.atlas_width, settings.atlas_height) || !v->radiance.init(host, settings) ||
        !v->free_entries.reserve(settings.max_cards)) {
        host.destroy(v);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = v;
    return AGES_OK;
}

ages_result AGES_CALL view_set_settings(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_settings* settings)
{
    if (!ctx || !settings) return AGES_ERR_INVALID_ARG;
    View* old = ctx->view(view);
    if (!old) return AGES_ERR_INVALID_HANDLE;
    ages_gi_settings accepted;
    ages_result r = accept_settings(settings, &accepted);
    if (r != AGES_OK) return r;
    View* fresh = nullptr;
    r = create_view(ctx, old->scene, accepted, &fresh);
    if (r != AGES_OK) return r;
    fresh->frame = old->frame;
    ctx->host.destroy(old);
    ctx->view_data[HandlePool::index(view.id)] = fresh;
    return AGES_OK;
}

ages_result AGES_CALL view_update(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_input* input,
                                  const ages_cview* probe_points, ages_gi_frame_counts* out)
{
    if (!ctx || !input || !out) return AGES_ERR_INVALID_ARG;
    if (input->size < sizeof(*input) || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (input->version != AGES_GI_FRAME_VERSION || out->version != AGES_GI_FRAME_VERSION) return AGES_ERR_VERSION;
    for (int a = 0; a < 3; ++a)
        if (!finite(input->camera_position[a]) || __builtin_fabs(input->camera_position[a]) > 1.0e12)
            return AGES_ERR_INVALID_ARG;
    if (probe_points && probe_points->count &&
        (!probe_points->data || probe_points->stride < sizeof(ages_vec3) || probe_points->count > (1u << 20)))
        return AGES_ERR_INVALID_ARG;
    View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;

    v->planned = 0;
    ++v->frame;
    memcpy(v->camera, input->camera_position, sizeof(v->camera));
    v->radiance.begin_frame(v->camera, v->frame);
    const uint32_t boost = (input->flags & AGES_GI_FRAME_CAMERA_CUT) ? kCutBoost : 1;
    for (uint32_t i = 0; i < v->entries.size(); ++i) {
        CardEntry& e = v->entries[i];
        if (input->flags & AGES_GI_FRAME_RECAPTURE_ALL) e.captured_frame = 0;
        if (input->flags & AGES_GI_FRAME_LIGHTING_CHANGED) e.direct_frame = e.indirect_frame = 0;
    }
    if (input->flags & AGES_GI_FRAME_LIGHTING_CHANGED) v->radiance.lighting_changed();

    if (!gather_wanted(ctx, *v) || !place_cards(*v) || !plan_captures(ctx, *v, boost) ||
        !plan_lighting(ctx, *v, &CardEntry::direct_frame, v->settings.direct_texels_per_frame, v->direct) ||
        !plan_lighting(ctx, *v, &CardEntry::indirect_frame, v->settings.indirect_texels_per_frame, v->indirect))
        return AGES_ERR_OUT_OF_MEMORY;
    request_probes(ctx, *v, probe_points);
    if (!v->radiance.schedule(v->settings.probe_traces_per_frame * boost, v->keys, v->traces) ||
        !build_card_table(ctx, *v))
        return AGES_ERR_OUT_OF_MEMORY;
    v->stats.probes_alive = v->radiance.alive();
    v->stats.probes_dropped = v->radiance.dropped();
    v->planned = 1;

    ages_gi_frame_counts c = {};
    c.size = sizeof(c);
    c.version = AGES_GI_FRAME_VERSION;
    c.card_count = v->gpu_cards.size();
    c.capture_count = v->captures.size();
    c.direct_count = v->direct.size();
    c.indirect_count = v->indirect.size();
    c.clipmap_count = v->radiance.level_count();
    c.indirection_count = v->radiance.indirection_count();
    c.probe_count = v->radiance.probe_high_water();
    c.probe_trace_count = v->traces.size();
    c.reset_flags = v->reset_flags;
    c.atlas_texels_used = v->atlas.used_texels();
    v->reset_flags = 0;
    *out = c;
    return AGES_OK;
}

ages_result AGES_CALL view_write(ages_plugin_ctx* ctx, ages_gi_view view, const ages_gi_frame_buffers* b)
{
    if (!ctx || !b || b->size < sizeof(*b)) return AGES_ERR_INVALID_ARG;
    if (b->version != AGES_GI_FRAME_VERSION) return AGES_ERR_VERSION;
    View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!v->planned) return AGES_ERR_STATE;
    const uint32_t levels = v->radiance.level_count();
    const uint32_t probes = v->radiance.probe_high_water();
    if (!view_fits(b->cards, v->gpu_cards.size(), sizeof(ages_gi_gpu_card)) ||
        !view_fits(b->captures, v->captures.size(), sizeof(ages_gi_capture_request)) ||
        !view_fits(b->direct, v->direct.size(), sizeof(uint32_t)) ||
        !view_fits(b->indirect, v->indirect.size(), sizeof(uint32_t)) ||
        !view_fits(b->clipmaps, levels, sizeof(ages_gi_gpu_clipmap)) ||
        !view_fits(b->indirection, v->radiance.indirection_count(), sizeof(uint32_t)) ||
        !view_fits(b->probes, probes, sizeof(ages_gi_gpu_probe)) ||
        !view_fits(b->probe_traces, v->traces.size(), sizeof(uint32_t)))
        return AGES_ERR_BUFFER_TOO_SMALL;

    copy_out(b->cards, v->gpu_cards.data(), v->gpu_cards.size());
    copy_out(b->captures, v->captures.data(), v->captures.size());
    copy_out(b->direct, v->direct.data(), v->direct.size());
    copy_out(b->indirect, v->indirect.data(), v->indirect.size());
    copy_out(b->indirection, v->radiance.indirection(), v->radiance.indirection_count());
    copy_out(b->probe_traces, v->traces.data(), v->traces.size());
    for (uint32_t l = 0; l < levels; ++l) {
        ages_gi_gpu_clipmap clipmap;
        v->radiance.clipmap(l, v->camera, &clipmap);
        memcpy(static_cast<uint8_t*>(b->clipmaps.data) + uint64_t(l) * b->clipmaps.stride, &clipmap, sizeof(clipmap));
    }
    for (uint32_t i = 0; i < probes; ++i) {
        ages_gi_gpu_probe probe;
        v->radiance.probe(i, v->camera, &probe);
        memcpy(static_cast<uint8_t*>(b->probes.data) + uint64_t(i) * b->probes.stride, &probe, sizeof(probe));
    }
    return AGES_OK;
}

ages_result AGES_CALL view_stats(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_view_stats* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_GI_FRAME_VERSION) return AGES_ERR_VERSION;
    const View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    ages_gi_view_stats s = v->stats;
    s.size = sizeof(s);
    s.version = AGES_GI_FRAME_VERSION;
    *out = s;
    return AGES_OK;
}

ages_result AGES_CALL view_get_settings(ages_plugin_ctx* ctx, ages_gi_view view, ages_gi_settings* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_GI_SETTINGS_VERSION) return AGES_ERR_VERSION;
    const View* v = ctx->view(view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    *out = v->settings;
    return AGES_OK;
}

}  // namespace gi
}  // namespace ages
