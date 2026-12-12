// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGTransformPoints.cpp, PCGDensityFilter.cpp, PCGSelfPruning.cpp,
//   PCGSpatialNoise.cpp and their Public/Elements headers
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Point operations: transform, density filter, self pruning, spatial noise.

#include "epic/data/point_index.hpp"
#include "epic/noise/noise.hpp"
#include "math/trig.hpp"
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

/* ---- TRANSFORM_POINTS --------------------------------------------------------- */
const ages_pcg_transform_points_settings kTransformDefaults = {
    {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}, {1, 1, 1}, 0, 0, 0, 0, 0, 1, 0, 0};

bool validate_transform(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_transform_points_settings*>(p);
    return check_vec(diag, s.offset_min, "offset_min") && check_vec(diag, s.offset_max, "offset_max") &&
           check_vec(diag, s.rotation_min, "rotation_min") && check_vec(diag, s.rotation_max, "rotation_max") &&
           check_vec(diag, s.scale_min, "scale_min") && check_vec(diag, s.scale_max, "scale_max");
}

Selector transform_target(const ages_pcg_transform_points_settings& s, const PointData* in)
{
    if (s.attribute_name) return selector_attribute(s.attribute_name);
    Selector last = selector_none();
    last.base = SEL_LAST;
    return selector_resolve(last, in->last, nullptr);
}

struct TransformOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx& ctx, const PointData*)
    {
        return !settings<ages_pcg_transform_points_settings>(ctx).apply_to_attribute;
    }
    static bool prepare(TaskCtx& ctx, const PointData* in, PointData* out)
    {
        const auto& s = settings<ages_pcg_transform_points_settings>(ctx);
        const uint32_t n = out->points.size();
        if (s.apply_to_attribute || !n) return true;
        if (!out->points.transform.data(n)) return false;
        (void)in;
        return !s.recompute_seed || out->points.seed.data(n) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_transform_points_settings>(ctx);
        const Frame frame = out->frame;
        const Vec3 omin = frame.to_c(s.offset_min), omax = frame.to_c(s.offset_max);
        const Vec3 smin = frame.scale_to_c(s.scale_min), smax = frame.scale_to_c(s.scale_max);
        Selector target = selector_none();
        const AccessTarget access_out = access(static_cast<PcgData*>(out));
        if (s.apply_to_attribute) {
            target = transform_target(s, in);
            const int32_t type = selector_type(access(static_cast<const PcgData*>(in)), target);
            if (type != AGES_PCG_ATTR_TRANSFORM) {
                warn(ctx, "apply to attribute needs an existing transform attribute");
                return true;
            }
        }
        for (uint32_t i = begin; i < end; ++i) {
            const Point& base = in->points.get(i);
            RandomStream stream(compute_seed(ctx.seed, base.seed));
            Vec3 offset, rotation, scale;
            for (int a = 0; a < 3; ++a)
                at(offset, a) = static_cast<float>(stream.frand_range(comp(omin, a), comp(omax, a)));
            for (int a = 0; a < 3; ++a)
                at(rotation, a) =
                    static_cast<float>(stream.frand_range(comp(s.rotation_min, a), comp(s.rotation_max, a)));
            if (s.uniform_scale) {
                scale = v3s(static_cast<float>(stream.frand_range(smin.x, smax.x)));
            } else {
                for (int a = 0; a < 3; ++a)
                    at(scale, a) = static_cast<float>(stream.frand_range(comp(smin, a), comp(smax, a)));
            }

            Xform source = base.transform;
            if (s.apply_to_attribute) {
                Value v;
                if (!selector_read(access(static_cast<const PcgData*>(in)), target, i, &v)) continue;
                static_assert(sizeof(Xform) == 10 * sizeof(double), "transform values are rot, pos, scale");
                memcpy(&source, v.d, sizeof source);
            }
            const Xform c = frame.to_c(source);
            const Quat random = qfrom_euler(rotation);
            Xform result;
            result.pos = s.absolute_offset ? c.pos + offset : c.pos + qrotate(c.rot, offset);
            result.rot = s.absolute_rotation ? random : qnormalize(qmul(c.rot, random));
            result.scale = s.absolute_scale ? scale : c.scale * scale;
            const Xform host = frame.to_h(result);
            if (s.apply_to_attribute) {
                if (!selector_write(access_out, target, i, value_transform(host))) return false;
                continue;
            }
            out->points.transform.data(out->points.size())[i] = host;
            if (s.recompute_seed)
                out->points.seed.data(out->points.size())[i] = seed_from_position(result.pos, out->seed_quantum);
        }
        if (s.apply_to_attribute) out->last = target;
        return true;
    }
};

/* ---- DENSITY_FILTER ----------------------------------------------------------- */
const ages_pcg_density_filter_settings kDensityDefaults = {0.5f, 1.0f, 0, 0, 0, 0};

bool validate_density(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_density_filter_settings*>(p);
    return check_finite(diag, &s.lower_bound, 1, "lower_bound") && check_finite(diag, &s.upper_bound, 1, "upper_bound");
}

struct DensityRule {
    float lo, hi, alpha, beta;
    bool none, all, normalize;
};
DensityRule density_rule(const ages_pcg_density_filter_settings& s)
{
    DensityRule r = {};
    r.lo = s.lower_bound < s.upper_bound ? s.lower_bound : s.upper_bound;
    r.hi = s.lower_bound < s.upper_bound ? s.upper_bound : s.lower_bound;
    const bool invert = s.invert_filter != 0;
    r.normalize = s.normalize_output_density && !invert && !s.keep_zero_density_points;
    r.none = (r.hi <= 0.0f && !invert) || (r.lo == 0.0f && r.hi >= 1.0f && invert);
    r.all = (r.lo <= 0.0f && r.hi >= 1.0f && !invert) || (r.lo == 0.0f && r.hi == 0.0f && invert);
    if (dabs(double(r.hi) - r.lo) <= kSmall) {
        r.alpha = 0.0f;
        r.beta = 0.5f;
    } else {
        r.alpha = 1.0f / (r.hi - r.lo);
        r.beta = -r.alpha * r.lo;
    }
    return r;
}

struct DensityOp {
    static constexpr bool kFilter = true;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx& ctx, const PointData*, PointData* out)
    {
        const auto& s = settings<ages_pcg_density_filter_settings>(ctx);
        const DensityRule r = density_rule(s);
        const uint32_t n = out->points.size();
        if (!n || r.none || r.all || (!r.normalize && !s.keep_zero_density_points)) return true;
        return out->points.density.data(n) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t* keep, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_density_filter_settings>(ctx);
        const DensityRule r = density_rule(s);
        if (r.all && !r.none) return true;
        float* density = (r.normalize || s.keep_zero_density_points) && !r.none
                             ? out->points.density.data(out->points.size())
                             : nullptr;
        for (uint32_t i = begin; i < end; ++i) {
            if (r.none) {
                keep[i] = 0;
                continue;
            }
            const float d = in->points.density.get(i);
            const bool in_range = d >= r.lo && d <= r.hi;
            if (in_range != (s.invert_filter != 0)) {
                if (r.normalize) density[i] = d * r.alpha + r.beta;
            } else if (s.keep_zero_density_points) {
                density[i] = 0.0f;
            } else {
                keep[i] = 0;
            }
        }
        return true;
    }
};

/* ---- SELF_PRUNING ------------------------------------------------------------- */
const ages_pcg_self_pruning_settings kPruneDefaults = {AGES_PCG_PRUNE_LARGE_TO_SMALL, AGES_PCG_NONE, 0.25f, 1, 0, 0};

bool validate_prune(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_self_pruning_settings*>(p);
    return check_enum(diag, s.pruning_type, AGES_PCG_PRUNE_REMOVE_DUPLICATES, "pruning_type") &&
           check_enum(diag, s.use_collision, 0, "use_collision") &&
           check_finite(diag, &s.radius_similarity_factor, 1, "radius_similarity_factor") &&
           check_selector(strings, s.comparison_sel, diag, "comparison_sel");
}

struct PruneKey {
    double size;
    int32_t seed;
};

// Is a before b when ordering from small to large?
bool prune_less(const PruneKey& a, const PruneKey& b, double factor, bool random)
{
    if (a.size * factor < b.size) return true;
    if (!random || b.size * factor < a.size) return false;
    return a.seed < b.seed;
}

// The "similar size" comparison is not transitive, which std::sort may not
// survive, so this is a plain merge sort (stable, always in range).
template <class Less>
void merge_sort(uint32_t* items, uint32_t* temp, uint32_t n, Less less)
{
    for (uint32_t width = 1; width < n; width *= 2) {
        for (uint32_t lo = 0; lo < n; lo += 2 * width) {
            const uint32_t mid = lo + width < n ? lo + width : n;
            const uint32_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            uint32_t a = lo, b = mid, at = lo;
            while (a < mid && b < hi) temp[at++] = less(items[b], items[a]) ? items[b++] : items[a++];
            while (a < mid) temp[at++] = items[a++];
            while (b < hi) temp[at++] = items[b++];
        }
        memcpy(items, temp, size_t(n) * sizeof(uint32_t));
    }
}

// Writes the order in which points claim space. False when the comparison
// attribute can't be used (the input then produces no output).
bool prune_order(TaskCtx& ctx, const PointData* in, uint32_t* order, uint32_t* temp, PruneKey* keys)
{
    const auto& s = settings<ages_pcg_self_pruning_settings>(ctx);
    const uint32_t n = in->points.size();
    const bool by_size = s.pruning_type == AGES_PCG_PRUNE_LARGE_TO_SMALL ||
                         s.pruning_type == AGES_PCG_PRUNE_SMALL_TO_LARGE;
    const bool random = s.randomized_pruning != 0;
    for (uint32_t i = 0; i < n; ++i) {
        order[i] = i;
        keys[i] = PruneKey{0.0, in->points.seed.get(i)};
    }
    if (random && !by_size) {
        merge_sort(order, temp, n, [keys](uint32_t a, uint32_t b) { return keys[a].seed < keys[b].seed; });
        return true;
    }

    Selector sel;
    if (!read_selector(*ctx.strings, s.comparison_sel, selector_property(PROP_EXTENTS), &sel)) return false;
    sel = selector_resolve(sel, in->last, nullptr);
    if (sel.base == SEL_PROPERTY && sel.property == PROP_EXTENTS && !sel.extractor_count) {
        for (uint32_t i = 0; i < n; ++i)
            keys[i].size = length_sq(box_extent(density_bounds(point_to_c(in->frame, in->points.get(i)))));
    } else {
        const AccessTarget target = access(static_cast<const PcgData*>(in));
        const int32_t type = selector_type(target, sel);
        const bool vector = type == AGES_PCG_ATTR_VEC2 || type == AGES_PCG_ATTR_VEC3 || type == AGES_PCG_ATTR_VEC4;
        if (!vector && !attr_type_numeric(type)) {
            warn(ctx, "the comparison attribute is missing or not a number");
            return false;
        }
        for (uint32_t i = 0; i < n; ++i) {
            Value v;
            if (!selector_read(target, sel, i, &v)) return false;
            if (vector) {
                const uint32_t width = attr_vector_width(type);
                for (uint32_t a = 0; a < width; ++a) keys[i].size += v.d[a] * v.d[a];
            } else {
                keys[i].size = value_number(v);
            }
        }
    }

    const double equality = 1.0 + double(s.radius_similarity_factor);
    const double factor = equality * equality;
    if (s.pruning_type == AGES_PCG_PRUNE_LARGE_TO_SMALL)
        merge_sort(order, temp, n, [=](uint32_t a, uint32_t b) { return prune_less(keys[b], keys[a], factor, random); });
    else
        merge_sort(order, temp, n, [=](uint32_t a, uint32_t b) { return prune_less(keys[a], keys[b], factor, random); });
    return true;
}

// The kept points of `in`, in input order; null on failure (*failed) or when
// there is no output.
PointData* prune(TaskCtx& ctx, const PointData* in, bool* failed)
{
    const auto& s = settings<ages_pcg_self_pruning_settings>(ctx);
    const uint32_t n = in->points.size();
    uint32_t* order = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    uint32_t* temp = ctx.scratch->alloc<uint32_t>(n ? n : 1);
    PruneKey* keys = ctx.scratch->alloc<PruneKey>(n ? n : 1);
    uint8_t* state = ctx.scratch->alloc<uint8_t>(n ? n : 1);  // 1 kept, 2 excluded
    const PointIndex* index = point_index(in);
    if (!order || !temp || !keys || !state || !index) {
        *failed = true;
        return nullptr;
    }
    if (!prune_order(ctx, in, order, temp, keys)) return nullptr;
    memset(state, 0, n);

    const bool duplicates = s.pruning_type == AGES_PCG_PRUNE_REMOVE_DUPLICATES;
    const double tolerance = units_per_cm(*ctx.space) * units_per_cm(*ctx.space) * kSmall;
    ages::Array<uint32_t> found;
    found.init(*ctx.host, AGES_MEM_TEMP);
    uint32_t kept = 0;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t i = order[k];
        if (state[i]) continue;
        state[i] = 1;
        ++kept;
        const Point p = in->points.get(i);
        Box query = density_bounds(p);
        if (duplicates) {
            const Vec3 centre = xpoint(p.transform, (p.bounds_min + p.bounds_max) * 0.5);
            query = box(centre, centre);
        }
        if (!index->query(query, found)) {
            *failed = true;
            return nullptr;
        }
        for (const uint32_t j : found) {
            if (state[j]) continue;
            if (duplicates && length_sq(in->points.transform.get(j).pos - p.transform.pos) > tolerance) continue;
            state[j] = 2;
        }
    }

    uint32_t* indices = ctx.scratch->alloc<uint32_t>(kept ? kept : 1);
    PointData* out = nullptr;
    if (indices) {
        uint32_t at_kept = 0;
        for (uint32_t i = 0; i < n; ++i)
            if (state[i] == 1) indices[at_kept++] = i;
        out = point_data_gather(in, indices, kept);
    }
    if (!out) *failed = true;
    return out;
}

Step run_prune(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_self_pruning_settings>(ctx);
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        PointsRef ref;
        bool failed = false;
        if (!to_points(ctx, item(ctx, 0, i), &ref, &failed)) {
            if (failed) return out_of_memory(ctx);
            continue;
        }
        PointData* out = nullptr;
        if (s.pruning_type == AGES_PCG_PRUNE_NONE) {
            out = point_data_clone(ref.data);
            failed = !out;
        } else {
            out = prune(ctx, ref.data, &failed);
        }
        release(ref);
        if (failed || (out && !publish(ctx, 0, out))) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- SPATIAL_NOISE ------------------------------------------------------------ */
// Noise units per centimetre of world position.
constexpr double kNoisePerCm = 0.0001;

const ages_pcg_spatial_noise_settings kNoiseDefaults = {{{0, 0, 0, 1}, {0, 0, 0}, {1, 1, 1}},
                                                        {100000, 100000, 100000},
                                                        1.0,
                                                        AGES_PCG_NOISE_PERLIN_2D,
                                                        AGES_PCG_NOISEMASK_PERLIN,
                                                        4,
                                                        0,
                                                        0.0f,
                                                        1.0f,
                                                        AGES_PCG_NONE,
                                                        AGES_PCG_NONE,
                                                        0,
                                                        8,
                                                        2,
                                                        1.0f,
                                                        1.0f,
                                                        1.0f,
                                                        0,
                                                        0};

bool validate_noise(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_spatial_noise_settings*>(p);
    const float values[] = {s.brightness, s.contrast, s.edge_blend_distance, s.edge_blend_curve_offset,
                            s.edge_blend_curve_intensity};
    return check_enum(diag, s.mode, AGES_PCG_NOISE_EDGE_MASK_2D, "mode") &&
           check_enum(diag, s.edge_mask_mode, AGES_PCG_NOISEMASK_FBM, "edge_mask_mode") &&
           check_finite(diag, &s.transform.rot.x, 4, "transform") && check_vec(diag, s.transform.pos, "transform") &&
           check_vec(diag, s.transform.scale, "transform") && check_vec(diag, s.random_offset, "random_offset") &&
           check_finite(diag, &s.voronoi_cell_randomness, 1, "voronoi_cell_randomness") &&
           check_finite(diag, values, 5, "brightness/contrast/edge blend") &&
           check_selector(strings, s.value_target_sel, diag, "value_target_sel") &&
           check_selector(strings, s.voronoi_cell_id_sel, diag, "voronoi_cell_id_sel");
}

struct NoiseSpace {
    Xform noise;       // settings transform, canonical
    double scale;      // noise units per host unit
    Vec3 offset;       // noise units
    Xform generator;   // the box tiling and edge masks refer to
    Vec2 box_min, box_max;  // generator local
    int32_t iterations;
};

NoiseSpace noise_space(const TaskCtx& ctx)
{
    const auto& s = settings<ages_pcg_spatial_noise_settings>(ctx);
    const Frame frame = frame_of(ctx);
    const CellInfo& cell = *ctx.cell;
    NoiseSpace n;
    n.noise = frame.to_c(s.transform);
    n.scale = kNoisePerCm / units_per_cm(*ctx.space);
    RandomStream stream(s.force_no_use_seed ? kDefaultSeed : ctx.seed);
    const float fx = stream.frand();
    const float fy = stream.frand();
    const float fz = stream.frand();
    n.offset = frame.scale_to_c(s.random_offset) * v3(fx, fy, fz);
    n.iterations = s.iterations < 1 ? 1 : (s.iterations > 100 ? 100 : s.iterations);

    // A partitioned cell tiles over its own slab; otherwise the generator box.
    const Box slab = frame.to_c(cell.cell_box);
    const double far_away = kFarAway / 2;
    Vec3 half;
    n.generator = xform_identity();
    if (slab.min.x > -far_away && slab.max.x < far_away && slab.min.y > -far_away && slab.max.y < far_away) {
        n.generator.pos = v3((slab.min.x + slab.max.x) * 0.5, (slab.min.y + slab.max.y) * 0.5,
                             frame.to_c(cell.generator_transform.pos).z);
        half = box_extent(slab);
    } else {
        n.generator.pos = frame.to_c(cell.generator_transform.pos);
        n.generator.rot = frame.to_c(cell.generator_transform.rot);
        half = frame.scale_to_c(cell.generator_half_extents * vabs(cell.generator_transform.scale));
    }
    n.box_min = Vec2{-half.x, -half.y};
    n.box_max = Vec2{half.x, half.y};
    return n;
}

struct LocalCoords {
    double x0, x1, y0, y1, fx, fy;
};
LocalCoords local_coords(const NoiseSpace& n, Vec3 position)
{
    const Vec3 local = xpoint_inverse(n.generator, position);
    const double sx = n.noise.scale.x * n.scale, sy = n.noise.scale.y * n.scale;
    const double left = local.x - n.box_min.x, right = local.x - n.box_max.x;
    const double top = local.y - n.box_min.y, bottom = local.y - n.box_max.y;
    const double wx = n.box_max.x - n.box_min.x, wy = n.box_max.y - n.box_min.y;
    LocalCoords c;
    c.x0 = left * sx;
    c.x1 = right * sx;
    c.y0 = top * sy;
    c.y1 = bottom * sy;
    c.fx = dabs(wx) <= kSmall ? 0.0 : dclamp(left / wx, 0.0, 1.0);
    c.fy = dabs(wy) <= kSmall ? 0.0 : dclamp(top / wy, 0.0, 1.0);
    return c;
}

Vec2 noise_position(const NoiseSpace& n, Vec3 position)
{
    const Vec3 q = xpoint(n.noise, position) * n.scale + n.offset;
    return Vec2{q.x, q.y};
}

double fractal(uint32_t mode, Vec2 p, int32_t iterations)
{
    if (mode == AGES_PCG_NOISEMASK_CAUSTIC) return noise_caustic2(p, iterations);
    if (mode == AGES_PCG_NOISEMASK_FBM) return noise_fbm2(p, iterations);
    return noise_perlin2(p, iterations);
}

double edge_mask(const ages_pcg_spatial_noise_settings& s, const NoiseSpace& n, Vec3 position)
{
    const LocalCoords c = local_coords(n, position);
    const double distance = s.edge_blend_distance;
    double amount = 1.0;
    if (distance >= 0.01) {
        const double ux = dabs(c.x0) < dabs(c.x1) ? c.x0 : c.x1;
        const double uy = dabs(c.y0) < dabs(c.y1) ? c.y0 : c.y1;
        const double edge = dmin(dabs(ux), dabs(uy));
        amount = distance > edge ? dclamp((distance - edge) / distance, 0.0, 1.0) : 0.0;
    }
    if (!(amount > 0.0001)) return 1.0;
    const double noise = fractal(s.edge_mask_mode, noise_position(n, position), n.iterations);
    const double remapped = noise_contrast(noise, s.edge_blend_curve_intensity);
    const double offset = trig::pow(amount, s.edge_blend_curve_offset);
    const double noised = dlerp(dmin(offset, remapped * offset),
                                1.0 - dmin(1.0 - offset, (1.0 - remapped) * (1.0 - offset)), offset);
    return 1.0 - dclamp(noise_contrast(noised + s.brightness, s.contrast), 0.0, 1.0);
}

struct NoiseTargets {
    Selector value, cell_id;
    bool has_cell_id;
};
NoiseTargets noise_targets(const TaskCtx& ctx, const PointData* in)
{
    const auto& s = settings<ages_pcg_spatial_noise_settings>(ctx);
    NoiseTargets t = {};
    if (!read_selector(*ctx.strings, s.value_target_sel, selector_property(PROP_DENSITY), &t.value))
        t.value = selector_property(PROP_DENSITY);
    t.value = selector_resolve(t.value, in->last, nullptr);
    t.has_cell_id = s.mode == AGES_PCG_NOISE_VORONOI_2D &&
                    read_selector(*ctx.strings, s.voronoi_cell_id_sel, selector_none(), &t.cell_id) &&
                    t.cell_id.valid();
    if (t.has_cell_id) t.cell_id = selector_resolve(t.cell_id, in->last, nullptr);
    return t;
}

bool is_density(const Selector& s) { return s.base == SEL_PROPERTY && s.property == PROP_DENSITY && !s.extractor_count; }

struct NoiseOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx& ctx, const PointData* in)
    {
        const auto& s = settings<ages_pcg_spatial_noise_settings>(ctx);
        const NoiseTargets t = noise_targets(ctx, in);
        return is_density(t.value) && !t.has_cell_id &&
               !(s.mode == AGES_PCG_NOISE_VORONOI_2D && s.voronoi_orient_samples_to_cell_edge);
    }
    static bool prepare(TaskCtx& ctx, const PointData* in, PointData* out)
    {
        const auto& s = settings<ages_pcg_spatial_noise_settings>(ctx);
        const uint32_t n = out->points.size();
        if (!n) return true;
        const NoiseTargets t = noise_targets(ctx, in);
        if (is_density(t.value)) {
            if (!out->points.density.data(n)) return false;
        } else if (!selector_prepare(access(static_cast<PcgData*>(out)), t.value, AGES_PCG_ATTR_F64)) {
            warn(ctx, "the noise value target can't be written");
        }
        if (t.has_cell_id) selector_prepare(access(static_cast<PcgData*>(out)), t.cell_id, AGES_PCG_ATTR_F64);
        if (s.mode == AGES_PCG_NOISE_VORONOI_2D && s.voronoi_orient_samples_to_cell_edge)
            return out->points.transform.data(n) != nullptr;
        return true;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_spatial_noise_settings>(ctx);
        const Frame frame = out->frame;
        const NoiseSpace space = noise_space(ctx);
        const NoiseTargets t = noise_targets(ctx, in);
        const AccessTarget target = access(static_cast<PcgData*>(out));
        float* density = is_density(t.value) ? out->points.density.data(out->points.size()) : nullptr;

        const double width = space.box_max.x - space.box_min.x, height = space.box_max.y - space.box_min.y;
        const bool voronoi = s.mode == AGES_PCG_NOISE_VORONOI_2D;
        if (voronoi && s.tiling && (dabs(width) <= kSmall || dabs(height) <= kSmall)) {
            warn(ctx, "tiled voronoi needs a generator box with an area");
            return true;
        }
        VoronoiTiling tiling = {};
        if (voronoi && s.tiling) {
            const Vec2 interior = noise_position(space, v3(0, 0, 0));
            const Vec3 edge = space.noise.pos * (1.0 / units_per_cm(*ctx.space));
            tiling.enabled = true;
            tiling.resolution = s.tiled_voronoi_resolution < 1 ? 1 : s.tiled_voronoi_resolution;
            tiling.blend = s.tiled_voronoi_edge_blend_cell_count;
            if (tiling.blend < 0) tiling.blend = 0;
            tiling.interior_offset[0] = to_i32(dfloor(interior.x));
            tiling.interior_offset[1] = to_i32(dfloor(interior.y));
            tiling.edge_offset[0] = to_i32(dfloor(edge.x));
            tiling.edge_offset[1] = to_i32(dfloor(edge.y));
        }

        for (uint32_t i = begin; i < end; ++i) {
            const Vec3 position = frame.to_c(in->points.transform.get(i).pos);
            double value = 0.0, cell_id = 0.0;
            if (voronoi) {
                Vec2 at_noise;
                if (tiling.enabled) {
                    const Vec3 local = xpoint_inverse(space.generator, position);
                    const double centre = double(tiling.resolution) * 0.5 + 0.5;
                    at_noise = Vec2{local.x * (tiling.resolution / width) + centre,
                                    local.y * (tiling.resolution / height) + centre};
                } else {
                    at_noise = noise_position(space, position);
                }
                const Voronoi v =
                    noise_voronoi2(at_noise, dclamp(s.voronoi_cell_randomness, 0.0, 1.0), tiling);
                value = noise_contrast(s.brightness + v.distance_to_edge / space.scale, s.contrast);
                cell_id = v.id;
                if (s.voronoi_orient_samples_to_cell_edge) {
                    float yaw = 0.0f;
                    if (v.edge_direction.x != 0.0 || v.edge_direction.y != 0.0)
                        yaw = atan2_deg(v.edge_direction.x, v.edge_direction.y);
                    out->points.transform.data(out->points.size())[i].rot =
                        frame.to_h(qfrom_euler(v3(0, yaw, 0)));
                }
            } else if (s.mode == AGES_PCG_NOISE_EDGE_MASK_2D) {
                value = edge_mask(s, space, position);
            } else {
                const uint32_t kind = s.mode == AGES_PCG_NOISE_CAUSTIC_2D ? AGES_PCG_NOISEMASK_CAUSTIC
                                      : s.mode == AGES_PCG_NOISE_FBM_2D   ? AGES_PCG_NOISEMASK_FBM
                                                                          : AGES_PCG_NOISEMASK_PERLIN;
                double raw;
                if (s.tiling) {
                    const LocalCoords c = local_coords(space, position);
                    raw = dlerp(dlerp(fractal(kind, Vec2{c.x0, c.y0}, space.iterations),
                                      fractal(kind, Vec2{c.x1, c.y0}, space.iterations), c.fx),
                                dlerp(fractal(kind, Vec2{c.x0, c.y1}, space.iterations),
                                      fractal(kind, Vec2{c.x1, c.y1}, space.iterations), c.fx),
                                c.fy);
                } else {
                    raw = fractal(kind, noise_position(space, position), space.iterations);
                }
                value = noise_contrast(s.brightness + raw, s.contrast);
            }

            if (density) density[i] = static_cast<float>(value);
            else selector_write(target, t.value, i, value_f64(value));
            if (t.has_cell_id) selector_write(target, t.cell_id, i, value_f64(cell_id));
        }
        if (t.value.base == SEL_ATTRIBUTE) out->last = t.value;
        return true;
    }
};

}  // namespace

void add_point_nodes(NodeRegistry& r)
{
    r.add(map_kind<TransformOp>(AGES_PCG_NODE_TRANSFORM_POINTS, "TransformPoints", NODE_USES_SEED | NODE_SPLITTABLE,
                                kTransformDefaults, &validate_transform));
    r.add(map_kind<DensityOp>(AGES_PCG_NODE_DENSITY_FILTER, "DensityFilter", NODE_CONTENT_CRC | NODE_SPLITTABLE,
                              kDensityDefaults, &validate_density));
    r.add(map_kind<NoiseOp>(AGES_PCG_NODE_SPATIAL_NOISE, "SpatialNoise",
                            NODE_USES_SEED | NODE_SPLITTABLE | NODE_CONTENT_CRC, kNoiseDefaults,
                            &validate_noise));

    NodeKind k = make_kind(AGES_PCG_NODE_SELF_PRUNING, "SelfPruning", NODE_CONTENT_CRC, kPointPins);
    k.settings_size = sizeof kPruneDefaults;
    k.default_settings = &kPruneDefaults;
    k.validate = &validate_prune;
    k.run_slice = &run_prune;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
