// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGDensityRemapElement.cpp, PCGBoundsModifier.cpp,
//   PCGPointExtentsModifier.cpp, PCGNormalToDensity.cpp, PCGSelectPoints.cpp, PCGMutateSeed.cpp,
//   PCGGenerateSeedElement.cpp, PCGAttributeNoise.cpp and their Public/Elements headers
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Nodes that change one property or attribute of each point.
#include <string.h>

#include "math/trig.hpp"
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

/* ---- DENSITY_REMAP ------------------------------------------------------------ */
const ages_pcg_density_remap_settings kRemapDefaults = {0.0f, 1.0f, 0.0f, 1.0f, 0, 0};

bool validate_remap(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_density_remap_settings*>(p);
    return check_finite(diag, &s.in_range_min, 4, "range");
}

struct RemapOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx&, const PointData*, PointData* out)
    {
        return !out->points.size() || out->points.density.data(out->points.size()) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_density_remap_settings>(ctx);
        const float lo = s.in_range_min < s.in_range_max ? s.in_range_min : s.in_range_max;
        const float hi = s.in_range_min < s.in_range_max ? s.in_range_max : s.in_range_min;
        const float in_size = s.in_range_max - s.in_range_min;
        const float slope = in_size == 0 ? 0 : (s.out_range_max - s.out_range_min) / in_size;
        const float intercept = in_size == 0 ? (s.out_range_min + s.out_range_max) / 2.f : s.out_range_min;
        float* density = out->points.density.data(out->points.size());
        for (uint32_t i = begin; i < end; ++i) {
            const float d = in->points.density.get(i);
            if (s.exclude_values_outside_input_range && (d < lo || d > hi)) continue;
            const float v = slope * (d - s.in_range_min) + intercept;
            density[i] = v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
        }
        return true;
    }
};

/* ---- BOUNDS_MODIFIER ---------------------------------------------------------- */
const ages_pcg_bounds_modifier_settings kBoundsDefaults = {
    {1, 1, 1}, {1, 1, 1}, AGES_PCG_BOUNDSMOD_SCALE, 0, 1.0f, 0};

bool validate_bounds(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_bounds_modifier_settings*>(p);
    return check_enum(diag, s.mode, AGES_PCG_BOUNDSMOD_SCALE, "mode") &&
           check_vec(diag, s.bounds_min, "bounds_min") && check_vec(diag, s.bounds_max, "bounds_max") &&
           check_finite(diag, &s.steepness, 1, "steepness");
}

struct BoundsOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx& ctx, const PointData*, PointData* out)
    {
        const uint32_t n = out->points.size();
        if (!n) return true;
        if (settings<ages_pcg_bounds_modifier_settings>(ctx).affect_steepness && !out->points.steepness.data(n))
            return false;
        return out->points.bounds_min.data(n) && out->points.bounds_max.data(n);
    }
    static bool range(TaskCtx& ctx, const PointData*, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_bounds_modifier_settings>(ctx);
        const uint32_t n = out->points.size();
        Vec3* lo = out->points.bounds_min.data(n);
        Vec3* hi = out->points.bounds_max.data(n);
        float* steep = s.affect_steepness ? out->points.steepness.data(n) : nullptr;
        const Box given = {v3(s.bounds_min.x, s.bounds_min.y, s.bounds_min.z),
                           v3(s.bounds_max.x, s.bounds_max.y, s.bounds_max.z)};
        const auto clamp01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
        for (uint32_t i = begin; i < end; ++i) {
            Box b = {lo[i], hi[i]};
            switch (s.mode) {
            case AGES_PCG_BOUNDSMOD_SET:
                b = given;
                if (steep) steep[i] = s.steepness;
                break;
            case AGES_PCG_BOUNDSMOD_INTERSECT:
                b = box_intersects(b, given) ? box_overlap(b, given) : Box{v3(0, 0, 0), v3(0, 0, 0)};
                if (steep && s.steepness < steep[i]) steep[i] = s.steepness;
                break;
            case AGES_PCG_BOUNDSMOD_INCLUDE:
                b = box_union(b, given);
                if (steep && s.steepness > steep[i]) steep[i] = s.steepness;
                break;
            case AGES_PCG_BOUNDSMOD_TRANSLATE:
                b.min = b.min + given.min;
                b.max = b.max + given.max;
                if (steep) steep[i] = clamp01(steep[i] + s.steepness);
                break;
            default:
                b.min = b.min * given.min;
                b.max = b.max * given.max;
                if (steep) steep[i] = clamp01(steep[i] * s.steepness);
                break;
            }
            lo[i] = b.min;
            hi[i] = b.max;
        }
        return true;
    }
};

/* ---- EXTENTS_MODIFIER --------------------------------------------------------- */
const ages_pcg_extents_modifier_settings kExtentsDefaults = {{1, 1, 1}, AGES_PCG_EXTMOD_SET, 0};

bool validate_extents(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_extents_modifier_settings*>(p);
    return check_enum(diag, s.mode, AGES_PCG_EXTMOD_MULTIPLY, "mode") && check_vec(diag, s.extents, "extents");
}

struct ExtentsOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx&, const PointData*, PointData* out)
    {
        const uint32_t n = out->points.size();
        return !n || (out->points.bounds_min.data(n) && out->points.bounds_max.data(n));
    }
    static bool range(TaskCtx& ctx, const PointData*, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_extents_modifier_settings>(ctx);
        const uint32_t n = out->points.size();
        Vec3* lo = out->points.bounds_min.data(n);
        Vec3* hi = out->points.bounds_max.data(n);
        const Vec3 e = v3(s.extents.x, s.extents.y, s.extents.z);
        for (uint32_t i = begin; i < end; ++i) {
            const Vec3 center = (lo[i] + hi[i]) * 0.5;
            Vec3 half = (hi[i] - lo[i]) * 0.5;
            switch (s.mode) {
            case AGES_PCG_EXTMOD_MINIMUM: half = vmin(half, e); break;
            case AGES_PCG_EXTMOD_MAXIMUM: half = vmax(half, e); break;
            case AGES_PCG_EXTMOD_ADD: half = half + e; break;
            case AGES_PCG_EXTMOD_MULTIPLY: half = half * e; break;
            default: half = e; break;
            }
            lo[i] = center - half;
            hi[i] = center + half;
        }
        return true;
    }
};

/* ---- NORMAL_TO_DENSITY -------------------------------------------------------- */
// A zero normal means the host's up, so the default needs no space.
const ages_pcg_normal_to_density_settings kNormalDefaults = {{0, 0, 0}, 0.0, 1.0, AGES_PCG_N2D_SET, 0};

bool validate_normal(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_normal_to_density_settings*>(p);
    const double v[2] = {s.offset, s.strength};
    return check_enum(diag, s.density_mode, AGES_PCG_N2D_DIVIDE, "density_mode") &&
           check_vec(diag, s.normal, "normal") && check_finite(diag, v, 2, "offset/strength");
}

struct NormalOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx&, const PointData*, PointData* out)
    {
        return !out->points.size() || out->points.density.data(out->points.size()) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_normal_to_density_settings>(ctx);
        const Frame frame = out->frame;
        Vec3 normal = frame.to_c(s.normal);
        const double len = length(normal);
        normal = len > kSmall ? normal * (1.0 / len) : v3(0, 0, 1);
        const double exponent = 1.0 / (s.strength > 0.0001 ? s.strength : 0.0001);
        float* density = out->points.density.data(out->points.size());
        for (uint32_t i = begin; i < end; ++i) {
            const Vec3 up = qrotate(frame.to_c(in->points.transform.get(i).rot), v3(0, 0, 1));
            const double base = dclamp(dot(up, normal) + s.offset, 0.0, 1.0);
            const float v = base > 0.0 ? float(trig::pow(base, exponent)) : 0.0f;
            float& d = density[i];
            switch (s.density_mode) {
            case AGES_PCG_N2D_MINIMUM: d = d < v ? d : v; break;
            case AGES_PCG_N2D_MAXIMUM: d = d > v ? d : v; break;
            case AGES_PCG_N2D_ADD: d += v; break;
            case AGES_PCG_N2D_SUBTRACT: d -= v; break;
            case AGES_PCG_N2D_MULTIPLY: d *= v; break;
            case AGES_PCG_N2D_DIVIDE: d = v != 0.0f ? d / v : 0.0f; break;
            default: d = v; break;
            }
        }
        return true;
    }
};

/* ---- SELECT_POINTS ------------------------------------------------------------ */
const ages_pcg_select_points_settings kSelectDefaults = {0.1f, 0};

bool validate_select(const void* p, const Strings&, DiagSink& diag)
{
    return check_finite(diag, &static_cast<const ages_pcg_select_points_settings*>(p)->ratio, 1, "ratio");
}

// The original also returns nothing when ratio * point count is below one; that
// would depend on how the world is split into cells, so it is not kept.
struct SelectOp {
    static constexpr bool kFilter = true;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx& ctx, const PointData*, PointData* out)
    {
        const auto& s = settings<ages_pcg_select_points_settings>(ctx);
        const uint32_t n = out->points.size();
        if (!n || s.ratio >= 1.0f || !s.keep_zero_density_points) return true;
        return out->points.density.data(n) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t* keep, uint32_t begin, uint32_t end)
    {
        const auto& s = settings<ages_pcg_select_points_settings>(ctx);
        if (s.ratio >= 1.0f) return true;
        float* density = s.keep_zero_density_points ? out->points.density.data(out->points.size()) : nullptr;
        for (uint32_t i = begin; i < end; ++i) {
            RandomStream stream(compute_seed(ctx.seed, in->points.seed.get(i)));
            if (stream.frand() < s.ratio) continue;
            if (density) density[i] = 0.f;
            else keep[i] = 0;
        }
        return true;
    }
};

/* ---- MUTATE_SEED -------------------------------------------------------------- */
struct MutateOp {
    static constexpr bool kFilter = false;
    static bool parallel(TaskCtx&, const PointData*) { return true; }
    static bool prepare(TaskCtx&, const PointData*, PointData* out)
    {
        return !out->points.size() || out->points.seed.data(out->points.size()) != nullptr;
    }
    static bool range(TaskCtx& ctx, const PointData* in, PointData* out, uint8_t*, uint32_t begin, uint32_t end)
    {
        int32_t* seeds = out->points.seed.data(out->points.size());
        for (uint32_t i = begin; i < end; ++i) {
            const Vec3 at = out->frame.to_c(in->points.transform.get(i).pos);
            seeds[i] = compute_seed(seed_from_position(at, out->seed_quantum), ctx.seed, in->points.seed.get(i));
        }
        return true;
    }
};

/* ---- GENERATE_SEED ------------------------------------------------------------ */
const ages_pcg_generate_seed_settings kSeedDefaults = {AGES_PCG_SEEDSRC_RANDOM_STREAM, AGES_PCG_NONE, AGES_PCG_NONE,
                                                       1, AGES_PCG_NONE, 0};

bool validate_seed(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_generate_seed_settings*>(p);
    return check_enum(diag, s.source, AGES_PCG_SEEDSRC_HASH_STRING, "source") &&
           check_selector(strings, s.seed_source_sel, diag, "seed_source_sel") &&
           check_selector(strings, s.output_sel, diag, "output_sel");
}

uint32_t hash_bytes(uint32_t h, const void* data, uint32_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint32_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// A hash of a value that is stable across runs and platforms.
uint32_t hash_value(const Value& v, const Strings& strings)
{
    const uint32_t h = 2166136261u;
    switch (v.type) {
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: {
        // Ids are name hashes already; they don't depend on interning order.
        const uint32_t id = static_cast<uint32_t>(v.u);
        (void)strings;
        return hash_bytes(h, &id, sizeof id);
    }
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_BOOL:
    case AGES_PCG_ATTR_ASSET: return hash_bytes(h, &v.u, sizeof v.u);
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_F64: return hash_bytes(h, v.d, sizeof(double));
    default: return hash_bytes(h, v.d, attr_type_size(v.type));
    }
}

// Seeds come from one stream over the elements, in order.
Step run_generate_seed(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_generate_seed_settings>(ctx);
    Selector source = selector_none(), target = selector_none();
    source.base = SEL_LAST;
    read_selector(*ctx.strings, s.seed_source_sel, source, &source);
    read_selector(*ctx.strings, s.output_sel, selector_property(PROP_SEED), &target);
    RandomStream stream(ctx.seed);

    for (uint32_t k = 0; k < item_count(ctx, 0); ++k) {
        PointsRef ref;
        bool failed = false;
        if (!to_points(ctx, item(ctx, 0, k), &ref, &failed)) {
            if (failed) return out_of_memory(ctx);
            continue;
        }
        PointData* out = point_data_clone(ref.data);
        if (!out) {
            release(ref);
            return out_of_memory(ctx);
        }
        const Selector from = selector_resolve(source, ref.data->last, nullptr);
        const Selector to = selector_resolve(target, ref.data->last, &from);
        if (s.reset_seed_per_input) stream = RandomStream(ctx.seed);
        const AccessTarget in_access = access(ref.data);
        const AccessTarget out_access = access(static_cast<PcgData*>(out));
        uint32_t text_hash = 2166136261u;
        if (s.source == AGES_PCG_SEEDSRC_HASH_STRING && s.source_string != AGES_PCG_NONE) {
            const char* text = ctx.strings->at(s.source_string);
            if (text) text_hash = hash_bytes(text_hash, text, static_cast<uint32_t>(strlen(text)));
        }
        bool ok = to.base == SEL_PROPERTY || selector_prepare(out_access, to, AGES_PCG_ATTR_I32);
        const uint32_t n = out->points.size();
        for (uint32_t i = 0; ok && i < n; ++i) {
            int32_t seed = static_cast<int32_t>(stream.unsigned_int());
            if (s.source == AGES_PCG_SEEDSRC_HASH_STRING) {
                seed = compute_seed(static_cast<int32_t>(text_hash), seed);
            } else if (s.source == AGES_PCG_SEEDSRC_HASH_ATTRIBUTE) {
                Value v;
                if (selector_read(in_access, from, i, &v))
                    seed = compute_seed(static_cast<int32_t>(hash_value(v, *ctx.strings)), seed);
            }
            ok = selector_write(out_access, to, i, value_i32(seed));
        }
        release(ref);
        if (!ok) {
            data_free(out);
            return fail(ctx, "the seed can't be written to the output selector");
        }
        if (to.base != SEL_PROPERTY) out->last = to;
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

/* ---- ATTRIBUTE_NOISE ---------------------------------------------------------- */
const ages_pcg_attribute_noise_settings kNoiseAttrDefaults = {AGES_PCG_NONE, AGES_PCG_NONE, AGES_PCG_ANOISE_SET,
                                                              0.0f, 1.0f, 0, 0, 0, AGES_PCG_NONE, 0};

bool validate_attr_noise(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_attribute_noise_settings*>(p);
    return check_enum(diag, s.mode, AGES_PCG_ANOISE_MULTIPLY, "mode") &&
           check_finite(diag, &s.noise_min, 2, "noise range") &&
           check_selector(strings, s.input_sel, diag, "input_sel") &&
           check_selector(strings, s.output_sel, diag, "output_sel") &&
           check_selector(strings, s.custom_seed_sel, diag, "custom_seed_sel");
}

double apply_noise(const ages_pcg_attribute_noise_settings& s, double value, RandomStream& stream, bool integral,
                   bool clamp)
{
    const double noise = stream.frand_range(s.noise_min, s.noise_max);
    const auto as_type = [integral](double v) { return integral ? static_cast<double>(static_cast<int64_t>(v)) : v; };
    if (s.invert_source) value = as_type(1.0 - value);
    switch (s.mode) {
    case AGES_PCG_ANOISE_MINIMUM: value = as_type(value < noise ? value : noise); break;
    case AGES_PCG_ANOISE_MAXIMUM: value = as_type(value > noise ? value : noise); break;
    case AGES_PCG_ANOISE_ADD: value = as_type(value + noise); break;
    case AGES_PCG_ANOISE_MULTIPLY: value = as_type(value * noise); break;
    default: value = as_type(noise); break;
    }
    return clamp ? dclamp(value, 0.0, 1.0) : value;
}

// Components of the types noise applies to; 0 for the others.
uint32_t noise_width(int32_t type)
{
    switch (type) {
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_F64: return 1;
    case AGES_PCG_ATTR_VEC2: return 2;
    case AGES_PCG_ATTR_VEC3:
    case AGES_PCG_ATTR_EULER: return 3;
    case AGES_PCG_ATTR_VEC4:
    case AGES_PCG_ATTR_QUAT: return 4;
    default: return 0;
    }
}

Step run_attribute_noise(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_attribute_noise_settings>(ctx);
    Selector input = selector_none(), output = selector_none(), custom = selector_none();
    read_selector(*ctx.strings, s.input_sel, selector_property(PROP_DENSITY), &input);
    Selector same = selector_none();
    same.base = SEL_SOURCE;
    read_selector(*ctx.strings, s.output_sel, same, &output);
    custom.base = SEL_LAST;
    read_selector(*ctx.strings, s.custom_seed_sel, custom, &custom);

    for (uint32_t k = 0; k < item_count(ctx, 0); ++k) {
        PointsRef ref;
        bool failed = false;
        if (!to_points(ctx, item(ctx, 0, k), &ref, &failed)) {
            if (failed) return out_of_memory(ctx);
            continue;
        }
        const Selector from = selector_resolve(input, ref.data->last, nullptr);
        const Selector to = selector_resolve(output, ref.data->last, &from);
        const Selector seeds = selector_resolve(custom, ref.data->last, nullptr);
        const AccessTarget in_access = access(ref.data);
        const int32_t type = selector_type(in_access, from);
        const uint32_t width = noise_width(type);
        if (!width) {
            warn(ctx, "attribute noise needs a numeric or vector attribute; the input was skipped");
            release(ref);
            continue;
        }
        PointData* out = point_data_clone(ref.data);
        if (!out) {
            release(ref);
            return out_of_memory(ctx);
        }
        const AccessTarget out_access = access(static_cast<PcgData*>(out));
        const bool clamp = s.clamp_result || (to.base == SEL_PROPERTY && to.property == PROP_DENSITY);
        const bool integral = type == AGES_PCG_ATTR_I32 || type == AGES_PCG_ATTR_I64;
        bool ok = to.base == SEL_PROPERTY || selector_prepare(out_access, to, type);
        const uint32_t n = out->points.size();
        for (uint32_t i = 0; ok && i < n; ++i) {
            int32_t element = ref.data->points.seed.get(i);
            if (s.has_custom_seed_source) {
                Value v;
                if (selector_read(in_access, seeds, i, &v)) element = static_cast<int32_t>(value_number(v));
            }
            RandomStream stream(compute_seed(ctx.seed, element));
            Value v;
            if (!selector_read(in_access, from, i, &v)) continue;
            if (integral) {
                v.i = static_cast<int64_t>(
                    apply_noise(s, static_cast<double>(v.i), stream, true, clamp));
            } else if (type == AGES_PCG_ATTR_F32) {
                v.d[0] = static_cast<float>(apply_noise(s, v.d[0], stream, false, clamp));
            } else {
                for (uint32_t a = 0; a < width; ++a) v.d[a] = apply_noise(s, v.d[a], stream, false, clamp);
            }
            ok = selector_write(out_access, to, i, v);
        }
        release(ref);
        if (!ok) {
            data_free(out);
            return fail(ctx, "attribute noise can't be written to the output selector");
        }
        if (to.base != SEL_PROPERTY) out->last = to;
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_modifier_nodes(NodeRegistry& r)
{
    constexpr uint32_t kMap = NODE_CONTENT_CRC | NODE_SPLITTABLE;
    r.add(map_kind<RemapOp>(AGES_PCG_NODE_DENSITY_REMAP, "DensityRemap", kMap, kRemapDefaults, &validate_remap));
    r.add(map_kind<BoundsOp>(AGES_PCG_NODE_BOUNDS_MODIFIER, "BoundsModifier", kMap, kBoundsDefaults,
                             &validate_bounds));
    r.add(map_kind<ExtentsOp>(AGES_PCG_NODE_EXTENTS_MODIFIER, "ExtentsModifier", kMap, kExtentsDefaults,
                              &validate_extents));
    r.add(map_kind<NormalOp>(AGES_PCG_NODE_NORMAL_TO_DENSITY, "NormalToDensity", kMap, kNormalDefaults,
                             &validate_normal));
    r.add(map_kind<SelectOp>(AGES_PCG_NODE_SELECT_POINTS, "SelectPoints", NODE_USES_SEED | kMap, kSelectDefaults,
                             &validate_select));

    NodeKind k = make_kind(AGES_PCG_NODE_MUTATE_SEED, "MutateSeed", NODE_USES_SEED | kMap, kPointPins);
    k.prepare = &MapNode<MutateOp>::prepare;
    k.run_slice = &MapNode<MutateOp>::slice;
    k.finish = &MapNode<MutateOp>::finish;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_GENERATE_SEED, "GenerateSeed", NODE_USES_SEED | NODE_CONTENT_CRC, kPointPins);
    k.settings_size = sizeof kSeedDefaults;
    k.default_settings = &kSeedDefaults;
    k.validate = &validate_seed;
    k.run_slice = &run_generate_seed;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_ATTRIBUTE_NOISE, "AttributeNoise", NODE_USES_SEED | NODE_CONTENT_CRC, kPointPins);
    k.settings_size = sizeof kNoiseAttrDefaults;
    k.default_settings = &kNoiseAttrDefaults;
    k.validate = &validate_attr_noise;
    k.run_slice = &run_attribute_noise;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
