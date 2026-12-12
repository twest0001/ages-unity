// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Groom cooking: validate the curves, decimate and resample them, choose and
// smooth the guides, pair strands with guides and write the blob. Single
// threaded, so the bytes depend only on the input.
#include "ages/core/core.hpp"
#include "ages/epic/ages_hair_epic.h"
#include "src/hair_blob.hpp"
#include "src/hair_cook.h"

namespace {

using namespace ages::dmath;
using ages::Array;
using ages::Host;
using ages::hair::align16;
using ages::hair::fnv1a;

struct Sample {
    ages_vec3 pos;
    float     radius;
};

uint32_t mix32(uint32_t v)
{
    v += 0x9E3779B9u;
    v = (v ^ (v >> 16)) * 0x85EBCA6Bu;
    v = (v ^ (v >> 13)) * 0xC2B2AE35u;
    return v ^ (v >> 16);
}

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

float arc_length(const Sample* s, uint32_t count)
{
    float length = 0.0f;
    for (uint32_t i = 1u; i < count; ++i) length += distance(s[i].pos, s[i - 1u].pos);
    return length;
}

// `out_count` >= 2 samples evenly spaced along the curve.
void resample(const Sample* in, uint32_t count, Sample* out, uint32_t out_count)
{
    const float total = arc_length(in, count);
    uint32_t segment = 0u;
    float before = 0.0f, size = distance(in[1].pos, in[0].pos);
    for (uint32_t k = 0u; k < out_count; ++k) {
        const float target = total * (float)k / (float)(out_count - 1u);
        while (segment + 2u < count && before + size < target) {
            before += size;
            ++segment;
            size = distance(in[segment + 1u].pos, in[segment].pos);
        }
        float t = size > 0.0f ? (target - before) / size : 0.0f;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        out[k].pos = lerp(in[segment].pos, in[segment + 1u].pos, t);
        out[k].radius = in[segment].radius + (in[segment + 1u].radius - in[segment].radius) * t;
    }
}

uint32_t unorm16(float v)
{
    v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    return (uint32_t)(v * 65535.0f + 0.5f);
}

ages_result check_input(const Host& host, const ages_hair_groom_desc& d, const ages_hair_cook_settings& s)
{
    const uint32_t ppg = s.points_per_guide;
    if ((ppg != 4u && ppg != 8u && ppg != 16u && ppg != 32u) ||
        s.points_per_strand == 1u || s.points_per_strand > AGES_HAIR_MAX_POINTS_PER_CURVE || s.max_guides == 0u ||
        !(s.guide_density >= 0.0f && s.guide_density <= 1.0f) ||
        !(s.curve_decimation >= 0.0f && s.curve_decimation <= 1.0f) ||
        !(s.vertex_decimation >= 0.0f && s.vertex_decimation <= 1.0f) ||
        !(s.strand_smoothing >= 0.0f && s.strand_smoothing <= 1.0f) ||
        !(s.default_thickness_mm > 0.0f && s.default_thickness_mm < 1000.0f)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (!d.positions || !d.curve_offsets || d.curve_count == 0u || d.curve_count > AGES_HAIR_MAX_CURVES ||
        d.curve_offsets[0] != 0u || d.curve_offsets[d.curve_count] != d.point_count) {
        host.logf(AGES_LOG_ERROR, "hair", "groom: bad curve count or offsets");
        return AGES_HAIR_ERR_BAD_CURVES;
    }
    for (uint32_t i = 0u; i < d.curve_count; ++i) {
        if (d.curve_offsets[i + 1u] < d.curve_offsets[i] + 2u || d.curve_offsets[i + 1u] > d.point_count) {
            host.logf(AGES_LOG_ERROR, "hair", "groom: curve %u has fewer than 2 points or bad offsets", i);
            return AGES_HAIR_ERR_BAD_CURVES;
        }
    }
    for (uint32_t i = 0u; i < d.point_count; ++i) {
        if (!finite3(d.positions[i]) || (d.radii && !(d.radii[i] >= 0.0f && __builtin_isfinite(d.radii[i])))) {
            host.logf(AGES_LOG_ERROR, "hair", "groom: point %u is not finite", i);
            return AGES_HAIR_ERR_BAD_CURVES;
        }
    }
    if (d.root_uvs) {
        for (uint32_t i = 0u; i < d.curve_count * 2u; ++i) {
            if (!__builtin_isfinite(d.root_uvs[i])) return AGES_HAIR_ERR_BAD_CURVES;
        }
    }
    return AGES_OK;
}

// The samples of input curve `c`.
bool load_curve(const ages_hair_groom_desc& d, uint32_t c, float default_radius, Array<Sample>& out)
{
    const uint32_t first = d.curve_offsets[c], count = d.curve_offsets[c + 1u] - first;
    if (!out.resize(count)) return false;
    for (uint32_t i = 0u; i < count; ++i) {
        out[i].pos = d.positions[first + i];
        out[i].radius = d.radii ? d.radii[first + i] : default_radius;
    }
    return true;
}

} // namespace

extern "C" void hair_cook_default_settings(ages_hair_cook_settings* out)
{
    out->points_per_guide = 8u;
    out->points_per_strand = 0u;
    out->guide_density = 0.1f;
    out->max_guides = 4096u;
    out->curve_decimation = 1.0f;
    out->vertex_decimation = 1.0f;
    out->strand_smoothing = 0.1f;
    out->default_thickness_mm = 0.1f;
    out->flags = 0u;
    out->seed = 1u;
}

extern "C" ages_result hair_cook_groom(const ages_host_api* api, const ages_hair_groom_desc* desc,
                                       const ages_hair_cook_settings* settings, const ages_writer* out)
{
    const Host host(api);
    const ages_hair_groom_desc& d = *desc;
    const ages_hair_cook_settings& s = *settings;
    const ages_result checked = check_input(host, d, s);
    if (checked != AGES_OK) return checked;

    const float meters_per_unit = host.space().meters_per_unit;
    const float default_radius = s.default_thickness_mm * 0.0005f / meters_per_unit;
    const bool imported = (s.flags & AGES_HAIR_COOK_IMPORTED_GUIDES) != 0u;

    // Render curves and imported guides.
    Array<uint32_t> render(host), marked(host), kept(host), order(host);
    for (uint32_t i = 0u; i < d.curve_count; ++i) {
        const bool guide = imported && d.guide_flags && d.guide_flags[i];
        if (!(guide ? marked.push(i) : render.push(i))) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (render.empty() || (imported && marked.empty())) {
        host.logf(AGES_LOG_ERROR, "hair", "groom: no strands or no imported guides");
        return AGES_HAIR_ERR_BAD_CURVES;
    }

    // Curve decimation: one curve per bucket.
    const uint32_t available = render.size();
    uint32_t curve_count = (uint32_t)((float)available * s.curve_decimation);
    curve_count = curve_count < 1u ? 1u : (curve_count > available ? available : curve_count);
    Array<uint32_t> picks(host);
    if (!picks.resize(curve_count)) return AGES_ERR_OUT_OF_MEMORY;
    ages_hair_epic_pick_curves(available, curve_count, s.seed, picks.data());
    for (uint32_t i = 0u; i < curve_count; ++i) {
        if (!kept.push(render[picks[i]])) return AGES_ERR_OUT_OF_MEMORY;
    }
    // Shuffled so that any prefix covers the groom.
    if (!(s.flags & AGES_HAIR_COOK_KEEP_ORDER)) {
        Array<uint32_t> shuffled(host);
        if (!order.resize(curve_count) || !shuffled.resize(curve_count)) return AGES_ERR_OUT_OF_MEMORY;
        ages_hair_epic_shuffle_curves(curve_count, s.seed, order.data());
        for (uint32_t i = 0u; i < curve_count; ++i) shuffled[i] = kept[order[i]];
        for (uint32_t i = 0u; i < curve_count; ++i) kept[i] = shuffled[i];
    }

    // Render points.
    Array<ages_hair_point> points(host), guide_points(host);
    Array<ages_hair_curve> curves(host), guide_curves(host);
    Array<float> radii(host), guide_radii(host), area(host);
    Array<Sample> source(host), reduced(host), final_samples(host);
    Array<ages_vec3> positions(host);
    Array<uint32_t> indices(host), links(host);
    float max_radius = 0.0f, max_length = 0.0f;
    uint32_t max_points = 0u;
    ages_vec3 lo = v3(3.0e38f, 3.0e38f, 3.0e38f), hi = v3(-3.0e38f, -3.0e38f, -3.0e38f);

    auto append = [&](const Array<Sample>& c, Array<ages_hair_point>& to, Array<float>& to_radii,
                      Array<ages_hair_curve>& to_curves, uint32_t input) -> bool {
        ages_hair_curve curve = {};
        curve.first_point = to.size();
        curve.point_count = c.size();
        curve.length = arc_length(c.data(), c.size());
        if (d.root_uvs) {
            curve.root_u = d.root_uvs[input * 2u];
            curve.root_v = d.root_uvs[input * 2u + 1u];
        }
        curve.seed = mix32(s.seed * 31u + input);
        float walked = 0.0f;
        for (uint32_t i = 0u; i < c.size(); ++i) {
            if (i) walked += distance(c[i].pos, c[i - 1u].pos);
            ages_hair_point p = {{c[i].pos.x, c[i].pos.y, c[i].pos.z},
                                 unorm16(curve.length > 0.0f ? walked / curve.length : 0.0f) << 16};
            if (!to.push(p) || !to_radii.push(c[i].radius)) return false;
            max_radius = c[i].radius > max_radius ? c[i].radius : max_radius;
            const ages_vec3 q = c[i].pos;
            lo = v3(q.x < lo.x ? q.x : lo.x, q.y < lo.y ? q.y : lo.y, q.z < lo.z ? q.z : lo.z);
            hi = v3(q.x > hi.x ? q.x : hi.x, q.y > hi.y ? q.y : hi.y, q.z > hi.z ? q.z : hi.z);
        }
        return to_curves.push(curve);
    };

    for (uint32_t i = 0u; i < curve_count; ++i) {
        const uint32_t input = kept[i];
        if (!load_curve(d, input, default_radius, source)) return AGES_ERR_OUT_OF_MEMORY;
        const uint32_t n = source.size();
        uint32_t target = (uint32_t)__builtin_ceilf((float)n * s.vertex_decimation);
        target = target < 2u ? 2u : (target > n ? n : target);
        if (target < n) {
            if (!positions.resize(n) || !indices.resize(target) || !links.resize(n) || !area.resize(n) ||
                !reduced.resize(target)) {
                return AGES_ERR_OUT_OF_MEMORY;
            }
            for (uint32_t k = 0u; k < n; ++k) positions[k] = source[k].pos;
            ages_hair_epic_decimate_curve(positions.data(), n, target, indices.data(), area.data(), links.data());
            for (uint32_t k = 0u; k < target; ++k) reduced[k] = source[indices[k]];
        } else {
            if (!reduced.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t k = 0u; k < n; ++k) reduced[k] = source[k];
        }
        const uint32_t out_count = s.points_per_strand ? s.points_per_strand : reduced.size();
        if (out_count > AGES_HAIR_MAX_POINTS_PER_CURVE) {
            host.logf(AGES_LOG_ERROR, "hair", "groom: curve %u keeps %u points (limit %u); set points_per_strand",
                      input, out_count, (uint32_t)AGES_HAIR_MAX_POINTS_PER_CURVE);
            return AGES_HAIR_ERR_BAD_CURVES;
        }
        if (!final_samples.resize(out_count)) return AGES_ERR_OUT_OF_MEMORY;
        if (s.points_per_strand) {
            resample(reduced.data(), reduced.size(), final_samples.data(), out_count);
        } else {
            for (uint32_t k = 0u; k < out_count; ++k) final_samples[k] = reduced[k];
        }
        max_points = out_count > max_points ? out_count : max_points;
        if (!append(final_samples, points, radii, curves, input)) return AGES_ERR_OUT_OF_MEMORY;
        max_length = curves.back().length > max_length ? curves.back().length : max_length;
    }

    // Guides: the imported curves, or a random subset of the strands.
    uint32_t guide_count;
    Array<uint32_t> guide_source(host);
    if (imported) {
        guide_count = marked.size();
        for (uint32_t i = 0u; i < guide_count; ++i) {
            if (!guide_source.push(marked[i])) return AGES_ERR_OUT_OF_MEMORY;
        }
    } else {
        guide_count = (uint32_t)((float)curve_count * s.guide_density);
        guide_count = guide_count < 1u ? 1u : (guide_count > curve_count ? curve_count : guide_count);
        const uint32_t limit = s.max_guides < AGES_HAIR_MAX_GUIDES ? s.max_guides : (uint32_t)AGES_HAIR_MAX_GUIDES;
        guide_count = guide_count > limit ? limit : guide_count;
        if (!picks.resize(guide_count)) return AGES_ERR_OUT_OF_MEMORY;
        ages_hair_epic_pick_curves(curve_count, guide_count, s.seed, picks.data());
        for (uint32_t i = 0u; i < guide_count; ++i) {
            if (!guide_source.push(kept[picks[i]])) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    const uint32_t cap = s.max_guides < AGES_HAIR_MAX_GUIDES ? s.max_guides : (uint32_t)AGES_HAIR_MAX_GUIDES;
    guide_count = guide_count > cap ? cap : guide_count;

    const uint32_t ppg = s.points_per_guide;
    Array<ages_vec3> guide_roots(host);
    for (uint32_t g = 0u; g < guide_count; ++g) {
        if (!load_curve(d, guide_source[g], default_radius, source) || !final_samples.resize(ppg) ||
            !positions.resize(ppg)) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
        resample(source.data(), source.size(), final_samples.data(), ppg);
        for (uint32_t k = 0u; k < ppg; ++k) positions[k] = final_samples[k].pos;
        ages_hair_epic_smooth_curve(positions.data(), ppg, 1.0f - s.strand_smoothing);
        for (uint32_t k = 0u; k < ppg; ++k) final_samples[k].pos = positions[k];
        if (!append(final_samples, guide_points, guide_radii, guide_curves, guide_source[g]) ||
            !guide_roots.push(positions[0])) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    Array<ages_hair_interp> interp(host);
    if (!interp.resize(curve_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0u; i < curve_count; ++i) {
        const ages_hair_point& p = points[curves[i].first_point];
        ages_hair_epic_select_guides(v3(p.pos[0], p.pos[1], p.pos[2]), guide_roots.data(), guide_count, s.flags,
                                     curves[i].seed, &interp[i]);
    }

    for (uint32_t i = 0u; i < points.size(); ++i) {
        points[i].radius_u |= unorm16(max_radius > 0.0f ? radii[i] / max_radius : 0.0f);
    }
    for (uint32_t i = 0u; i < guide_points.size(); ++i) {
        guide_points[i].radius_u |= unorm16(max_radius > 0.0f ? guide_radii[i] / max_radius : 0.0f);
    }

    // The blob.
    ages_hair_groom_header header = {};
    header.section_count = ages::hair::kGroomSections;
    header.curve_count = curve_count;
    header.point_count = points.size();
    header.guide_count = guide_count;
    header.guide_point_count = guide_points.size();
    header.points_per_guide = ppg;
    header.max_points_per_curve = max_points;
    header.max_radius = max_radius;
    header.max_strand_length = max_length;
    const float bounds[6] = {lo.x, lo.y, lo.z, hi.x, hi.y, hi.z};
    memcpy(header.bounds_min, bounds, sizeof(header.bounds_min));
    memcpy(header.bounds_max, bounds + 3, sizeof(header.bounds_max));

    const void* data[5] = {points.data(), curves.data(), interp.data(), guide_points.data(), guide_curves.data()};
    ages_hair_section sections[5] = {
        {AGES_HAIR_SECTION_POINTS, sizeof(ages_hair_point), 0u, points.size()},
        {AGES_HAIR_SECTION_CURVES, sizeof(ages_hair_curve), 0u, curves.size()},
        {AGES_HAIR_SECTION_INTERP, sizeof(ages_hair_interp), 0u, interp.size()},
        {AGES_HAIR_SECTION_GUIDE_POINTS, sizeof(ages_hair_point), 0u, guide_points.size()},
        {AGES_HAIR_SECTION_GUIDE_CURVES, sizeof(ages_hair_curve), 0u, guide_curves.size()},
    };
    uint64_t total = align16(sizeof(ages_asset_header) + sizeof(header) + sizeof(sections));
    for (int i = 0; i < 5; ++i) {
        sections[i].offset = total;
        total = align16(total + sections[i].count * sections[i].stride);
    }
    if (total > 0xFFFFFFFFull) return AGES_ERR_UNSUPPORTED;
    Array<uint8_t> blob(host);
    if (!blob.resize((uint32_t)total)) return AGES_ERR_OUT_OF_MEMORY; // zero-filled padding
    uint8_t* bytes = blob.data();
    memcpy(bytes + sizeof(ages_asset_header), &header, sizeof(header));
    memcpy(bytes + sizeof(ages_asset_header) + sizeof(header), sections, sizeof(sections));
    for (int i = 0; i < 5; ++i) memcpy(bytes + sections[i].offset, data[i], sections[i].count * sections[i].stride);

    ages_asset_header asset = {};
    asset.magic = AGES_ASSET_HAIR_GROOM;
    asset.version = AGES_HAIR_GROOM_VERSION;
    asset.total_size = total;
    asset.content_hash = fnv1a(bytes + sizeof(asset), total - sizeof(asset));
    memcpy(bytes, &asset, sizeof(asset));
    return out->write(out->user, bytes, total);
}
