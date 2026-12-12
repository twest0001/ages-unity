// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGSplineSampler.cpp, Public/Elements/PCGSplineSampler.h,
//   Private/Data/PCGSplineData.cpp, Private/Data/PCGPolyLineData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Points on, around or inside splines. The maths is canonical (right, forward,
// up); the original's forward/right axes map to canonical y/x. The medial axis
// used for the interior density falloff is a plain half-plane clipped Voronoi
// diagram instead of the original's geometry library call.
#include "epic/nodes/common.hpp"
#include "math/trig.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

enum : uint32_t { IN_SPLINE, IN_SHAPE, OUT_POINTS };
constexpr PinSpec kPins[] = {pin_in("Spline", AGES_PCG_DATA_CURVE | AGES_PCG_DATA_COMPOSITE, AGES_PCG_PINF_REQUIRED),
                             pin_in("Bounding Shape", AGES_PCG_DATA_SPATIAL), pin_out("Out", AGES_PCG_DATA_POINT)};

constexpr uint32_t kMaxMedialSites = 512;

const ages_pcg_spline_sampler_settings kDefaults = {
    0,       // falloff_curve_offset
    0,       // falloff_curve_keys
    AGES_PCG_SPLINE_DIM_ON_SPLINE, AGES_PCG_SPLINE_MODE_SUBDIVISION, AGES_PCG_SPLINE_FILL_FILL,
    1,       // subdivisions_per_segment
    1.0f,    // distance_increment: 1 host unit (the original's 100 cm)
    8, 8, 8, // num_samples, planar and height subdivisions
    0.0f, 0.0f, 0.0f, 0,  // offsets, random offset, fit_to_curve
    1.0f, 1.0f,           // interior spacing and border spacing
    0, AGES_PCG_SPLINE_ORIENT_UNIFORM, 0,
    0,                          // compute_flags
    0, 0, 0, 0, 0, 0, 0, 0, 0,  // attribute names (0 = default)
    0,
    1.0f,  // point_steepness: what the original gives a newly placed node
    AGES_PCG_SPLINE_SEED_FROM_POSITION, 0, 0};

bool validate(const void* p, const Strings& strings, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_spline_sampler_settings*>(p);
    const float floats[] = {s.distance_increment, s.start_offset,          s.end_offset,
                            s.max_random_offset_normalized, s.interior_sample_spacing,
                            s.interior_border_sample_spacing, s.point_steepness};
    if (!check_enum(diag, s.dimension, AGES_PCG_SPLINE_DIM_ON_INTERIOR, "dimension") ||
        !check_enum(diag, s.mode, AGES_PCG_SPLINE_MODE_NUM_SAMPLES, "mode") ||
        !check_enum(diag, s.fill, AGES_PCG_SPLINE_FILL_EDGES_ONLY, "fill") ||
        !check_enum(diag, s.interior_orientation, AGES_PCG_SPLINE_ORIENT_FOLLOW_CURVATURE, "interior_orientation") ||
        !check_enum(diag, s.seeding_mode, AGES_PCG_SPLINE_SEED_FROM_INDEX, "seeding_mode") ||
        !check_finite(diag, floats, 7, "spline sampler distances"))
        return false;
    if (s.subdivisions_per_segment < 0 || s.subdivisions_per_segment > (1 << 20))
        return bad_setting(diag, "subdivisions_per_segment");
    if (s.num_planar_subdivisions < 0 || s.num_planar_subdivisions > 1024)
        return bad_setting(diag, "num_planar_subdivisions");
    if (s.num_height_subdivisions < 0 || s.num_height_subdivisions > 1024)
        return bad_setting(diag, "num_height_subdivisions");
    if (s.mode == AGES_PCG_SPLINE_MODE_DISTANCE && !(s.distance_increment > 0))
        return bad_setting(diag, "distance_increment");
    if (s.dimension == AGES_PCG_SPLINE_DIM_ON_INTERIOR && !(s.interior_sample_spacing > 0))
        return bad_setting(diag, "interior_sample_spacing");
    if (s.falloff_curve_keys &&
        !check_array(strings, s.falloff_curve_offset, s.falloff_curve_keys, 2 * sizeof(float), 4, diag,
                     "falloff_curve"))
        return false;
    return true;
}

/* ---- input ------------------------------------------------------------------ */
struct Source {
    const SplineData* spline = nullptr;
    const Data* target = nullptr;  // surface the samples are projected onto
    ProjectionFlags flags;
};

// The spline inside a projection or intersection, as the original finds it.
bool find_spline(const Data* d, Source* out)
{
    if (data_kind(d) == AGES_PCG_DATA_SPLINE) {
        out->spline = static_cast<const SplineData*>(d);
        return true;
    }
    if (data_kind(d) != AGES_PCG_DATA_COMPOSITE) return false;
    const CompositeData* c = static_cast<const CompositeData*>(d);
    if (c->type == COMPOSITE_PROJECTION && c->children.size() >= 2) {
        if (!find_spline(c->children[0], out)) return false;
        out->target = c->children[1];
        out->flags.positions = c->projection.project_positions != 0;
        out->flags.rotations = c->projection.project_rotations != 0;
        out->flags.scales = c->projection.project_scales != 0;
        return true;
    }
    if (c->type == COMPOSITE_INTERSECTION)
        for (uint32_t i = 0; i < c->children.size(); ++i)
            if (find_spline(c->children[i], out)) return true;
    return false;
}

/* ---- output ----------------------------------------------------------------- */
struct Sampler {
    TaskCtx* ctx;
    const ages_pcg_spline_sampler_settings* s;
    Source source;
    PointData* out;
    Frame frame;
    bool failed;

    uint32_t name(uint32_t setting, const char* fallback) const { return setting ? setting : name_hash(fallback); }

    bool project(const Xform& at, const Box& local, Xform* projected) const
    {
        Point hit;
        if (!spatial_project(source.target, at, local, source.flags, &hit, nullptr)) return false;
        *projected = at;
        if (source.flags.positions) projected->pos = hit.transform.pos;
        if (source.flags.rotations) projected->rot = hit.transform.rot;
        if (source.flags.scales) projected->scale = hit.transform.scale;
        return true;
    }

    bool inside_shape(const Xform& at, const Box& local) const
    {
        const uint32_t n = item_count(*ctx, IN_SHAPE);
        if (s->unbounded || !n) return true;
        for (uint32_t i = 0; i < n; ++i) {
            Point sample;
            if (spatial_sample(item(*ctx, IN_SHAPE, i), at, local, &sample, nullptr)) return true;
        }
        return false;
    }

    // Drops points the cell does not own (unless unbounded) and appends.
    void push(const Point& p, const AttrRow* attrs)
    {
        if (failed) return;
        if (!s->unbounded && !point_in_cell(*ctx->cell, *ctx->space, frame.to_h(p.transform.pos))) return;
        if (out->points.size() >= AGES_PCG_MAX_POINTS_PER_DATA || !push_point(out, p, attrs)) failed = true;
    }

    int32_t seed(const Xform& at, const Vec3& local_position, int32_t index) const
    {
        if (s->seeding_mode != AGES_PCG_SPLINE_SEED_FROM_POSITION) return compute_seed(ctx->seed, index);
        const double quantum = source.spline->seed_quantum;
        const Vec3 p = s->seed_from_local_position ? local_position : at.pos;
        if (!s->seed_from_2d_position) return seed_from_position(p, quantum);
        const double inv = quantum > 0 ? 1.0 / quantum : 1.0;
        return compute_seed(to_i32(p.x * inv), to_i32(p.y * inv));
    }
};

/* ---- steps along the spline -------------------------------------------------- */
double segment_start(const SplineData* sp, int32_t segment) { return spline_distance_at_key(sp, segment); }

double segment_length(const SplineData* sp, int32_t segment)
{
    if (segment < 0 || segment >= int32_t(spline_segments(sp))) return 0;
    return segment_start(sp, segment + 1) - segment_start(sp, segment);
}

double key_at(const SplineData* sp, int32_t segment, double distance)
{
    return spline_key_at_distance(sp, segment_start(sp, segment) + distance);
}

double alpha_at(const SplineData* sp, int32_t segment, double distance)
{
    const int32_t n = int32_t(spline_segments(sp));
    if (n < 1 || segment < 0 || (segment == 0 && distance <= kSmall)) return 0;
    if (segment >= n) return 1;
    const double length_ = segment_length(sp, segment);
    return double(segment) / n + (length_ > 0 ? dclamp(distance, 0, length_) / length_ / n : 0);
}

// Signed ratio of the second derivative's normal part to the first derivative.
double curvature_at(const SplineData* sp, double key)
{
    const int32_t segments = int32_t(spline_segments(sp)), n = int32_t(sp->control.size());
    int32_t i = int32_t(dclamp(key, 0, double(segments)));
    if (i >= segments) i = segments - 1;
    const SplinePoint& a = sp->control[uint32_t(i)];
    const SplinePoint& b = sp->control[uint32_t((i + 1) % n)];
    if (a.interp != AGES_PCG_INTERP_CURVE) return 0;
    const double t = dclamp(key - i, 0, 1);
    const Vec3 first = spline_derivative(sp, key);
    const Vec3 second = a.position * (12 * t - 6) + a.leave * (6 * t - 4) + b.position * (6 - 12 * t) +
                        b.arrive * (6 * t - 2);
    const double speed = dmax(length(first), kSmall);
    const Vec3 forward = first / speed;
    const Vec3 normal = second - forward * dot(second, forward);
    const Vec3 right = qunrotate(sp->transform.rot, qrotate(spline_transform(sp, key).rot, v3(1, 0, 0)));
    const double side = dot(right, normal);
    const double curvature = length(normal) / speed;
    return side > 0 ? curvature : (side < 0 ? -curvature : 0);
}

struct Sample {
    Xform transform;  // world
    Vec3 local_position;
    Box box;
    double key, curvature, previous_delta, next_delta, alpha, distance;
    Vec3 arrive, leave;  // spline local
    int32_t index, segment, subsegment;
};

struct Stepper {
    const SplineData* sp;
    const ages_pcg_spline_sampler_settings* s;
    int32_t segments;
    int32_t sample_index = 0;
    int32_t segment = 0;
    double distance_to_segment = 0;
    // subdivision mode
    int32_t subpoint = 0;
    // distance modes
    double current = 0, increment = 0, start = 0, end = 0, max_offset = 0;
    int64_t count = 0, total = -1;
    RandomStream random;

    void init(const SplineData* spline, const ages_pcg_spline_sampler_settings& settings_, int32_t seed)
    {
        sp = spline;
        s = &settings_;
        segments = int32_t(spline_segments(spline));
        if (s->mode == AGES_PCG_SPLINE_MODE_SUBDIVISION) return;
        start = dmax(0.0, double(s->start_offset));
        current = start;
        end = spline_length(sp) - dmax(0.0, double(s->end_offset));
        const double span = end - start;
        if (s->mode == AGES_PCG_SPLINE_MODE_NUM_SAMPLES) total = s->num_samples;
        else if (s->fit_to_curve) total = s->distance_increment > 0 ? to_i64(span / s->distance_increment) : 0;
        if (total > 0) {
            const int64_t intervals = sp->closed ? total : (total > 2 ? total - 1 : 1);
            increment = span / double(intervals);
        } else {
            increment = s->distance_increment;
        }
        max_offset = dmax(0.0, double(s->max_random_offset_normalized)) * increment / 2.0;
        random = RandomStream(seed);
    }

    bool done() const
    {
        if (!segments) return true;
        if (s->mode == AGES_PCG_SPLINE_MODE_SUBDIVISION)
            return segment >= (sp->closed ? segments : segments + 1);
        // A negative sample count never matches, as in the original.
        return distance_to_segment + current > end + kSmall || count == total;
    }

    void step(Sample* r)
    {
        *r = Sample{};
        if (s->mode == AGES_PCG_SPLINE_MODE_SUBDIVISION) step_subdivision(r);
        else step_distance(r);
    }

    void place(Sample* r, double key)
    {
        r->key = key;
        r->transform = spline_transform(sp, key);
        r->local_position = spline_position(sp, key);
        r->box = box(v3s(-1), v3s(1));
    }

    Vec3 local_forward(const Sample& r) const
    {
        return qunrotate(sp->transform.rot, qrotate(r.transform.rot, v3(0, 1, 0)));
    }

    static double safe_scale(double v) { return dabs(v) <= kSmall ? kSmall : v; }

    void step_subdivision(Sample* r)
    {
        const int32_t previous = (segment > 0 ? segment : segments) - 1;
        // The last control point of an open spline is the end of the last segment.
        const bool last_point = segment == segments;
        const int32_t seg = last_point ? previous : segment;
        const double length_ = segment_length(sp, seg);
        const double sub_step = length_ / (s->subdivisions_per_segment + 1);
        const double along = last_point ? length_ : subpoint * sub_step;
        place(r, key_at(sp, seg, along));
        r->index = sample_index++;
        r->segment = sp->closed ? segment : seg;
        r->subsegment = subpoint;
        if (s->compute_flags & AGES_PCG_SPLINE_OUT_CURVATURE) r->curvature = curvature_at(sp, r->key);
        if (s->compute_flags & AGES_PCG_SPLINE_OUT_TANGENTS) {
            if (subpoint == 0) {
                const SplinePoint& c = sp->control[uint32_t(segment) % sp->control.size()];
                r->arrive = c.arrive;
                r->leave = c.leave;
            } else {
                r->arrive = r->leave = local_forward(*r);
            }
        }
        r->alpha = alpha_at(sp, seg, along);
        if (seg > 0 && !last_point && subpoint == 0) distance_to_segment += segment_length(sp, seg - 1);
        r->distance = distance_to_segment + along;

        const double factor = 0.5 * sub_step / safe_scale(r->transform.scale.y);
        double back = factor;
        if (subpoint == 0) {
            const double previous_length = segment_length(sp, previous);
            const Xform previous_end = spline_transform(sp, key_at(sp, previous, previous_length));
            if (length(previous_end.pos - r->transform.pos) <= kKindaSmall)
                back = 0.5 * previous_length /
                       (safe_scale(previous_end.scale.y) * (s->subdivisions_per_segment + 1));
        }
        r->box.min.y *= back;
        r->box.max.y *= factor;

        if (++subpoint > s->subdivisions_per_segment || last_point) {
            subpoint = 0;
            ++segment;
        }
    }

    void step_distance(Sample* r)
    {
        if (segment >= segments) {  // past the end: sample the final control point
            segment = segments - 1;
            current = segment_length(sp, segment);
            distance_to_segment = segment_start(sp, segment);
        }
        double offset = current;
        if (max_offset > kSmall || max_offset < -kSmall)
            offset += random.frand_range(float(-max_offset), float(max_offset));
        if (!sp->closed && distance_to_segment + offset < start) offset = start - distance_to_segment;
        if (!sp->closed && distance_to_segment + offset >= end) offset = end - distance_to_segment;

        double length_ = segment_length(sp, segment);
        place(r, key_at(sp, segment, offset));
        r->index = sample_index++;
        r->segment = segment;
        const double factor = 0.5 * increment / safe_scale(r->transform.scale.y);
        r->box.min.y *= factor;
        r->box.max.y *= factor;
        if (s->compute_flags & AGES_PCG_SPLINE_OUT_CURVATURE) r->curvature = curvature_at(sp, r->key);
        if (s->compute_flags & AGES_PCG_SPLINE_OUT_TANGENTS) r->arrive = r->leave = local_forward(*r);
        r->alpha = alpha_at(sp, segment, offset);
        r->distance = distance_to_segment + offset;

        current += increment;
        ++count;
        while (current > length_) {
            current -= length_;
            ++segment;
            distance_to_segment += length_;
            if (done() || length_ <= 0) break;
            length_ = segment_length(sp, segment);
        }
    }
};

/* ---- samples on and around the spline ----------------------------------------- */
// The attributes of one step: the spline's own plus the requested measures.
bool step_attributes(const Sampler& w, const Sample& r, AttrRow* attrs)
{
    const ages_pcg_spline_sampler_settings& s = *w.s;
    const uint32_t flags = s.compute_flags;
    bool ok = true;
    if (flags & AGES_PCG_SPLINE_OUT_DIRECTION_DELTA)
        ok = ok && attrs->set(w.name(s.direction_delta_name, "NextDirectionDelta"), value_f64(r.next_delta));
    if (flags & AGES_PCG_SPLINE_OUT_CURVATURE)
        ok = ok && attrs->set(w.name(s.curvature_name, "Curvature"), value_f64(r.curvature));
    if (flags & AGES_PCG_SPLINE_OUT_SEGMENT_INDEX)
        ok = ok && attrs->set(w.name(s.segment_index_name, "SegmentIndex"), value_i32(r.segment));
    if ((flags & AGES_PCG_SPLINE_OUT_SUBSEGMENT) && s.mode == AGES_PCG_SPLINE_MODE_SUBDIVISION)
        ok = ok && attrs->set(w.name(s.subsegment_index_name, "SubsegmentIndex"), value_i32(r.subsegment));
    if (flags & AGES_PCG_SPLINE_OUT_TANGENTS) {
        ok = ok && attrs->set(w.name(s.arrive_tangent_name, "ArriveTangent"), value_vec3(w.frame.to_h(r.arrive)));
        ok = ok && attrs->set(w.name(s.leave_tangent_name, "LeaveTangent"), value_vec3(w.frame.to_h(r.leave)));
    }
    if (flags & AGES_PCG_SPLINE_OUT_ALPHA)
        ok = ok && attrs->set(w.name(s.alpha_name, "Alpha"), value_f64(r.alpha));
    if (flags & AGES_PCG_SPLINE_OUT_DISTANCE)
        ok = ok && attrs->set(w.name(s.distance_name, "Distance"), value_f64(r.distance));
    if (flags & AGES_PCG_SPLINE_OUT_INPUT_KEY)
        ok = ok && attrs->set(w.name(s.input_key_name, "InputKey"), value_f32(float(r.key)));
    return ok;
}

void sample_on_spline(Sampler& w, const Sample& r, AttrRow* attrs)
{
    attrs->clear();
    if (!spline_attributes(w.source.spline, r.key, attrs) || !step_attributes(w, r, attrs)) {
        w.failed = true;
        return;
    }
    Point p = default_point();
    p.density = 1.0f;
    p.bounds_min = r.box.min;
    p.bounds_max = r.box.max;
    p.steepness = w.s->point_steepness;
    p.transform = r.transform;
    if (w.source.target && !w.project(r.transform, r.box, &p.transform)) return;
    // The shape is tested before projection, as in the original.
    if (!w.inside_shape(r.transform, r.box)) return;
    p.seed = w.seed(p.transform, r.local_position, r.index);
    w.push(p, attrs);
}

// A grid in the spline's cross section, clipped to the ellipse it spans.
void sample_volume_slice(Sampler& w, const Sample& r, AttrRow* attrs)
{
    const ages_pcg_spline_sampler_settings& s = *w.s;
    const int32_t planar = 1 + (s.dimension == AGES_PCG_SPLINE_DIM_ON_VERTICAL ? 0 : s.num_planar_subdivisions);
    const int32_t height = 1 + (s.dimension == AGES_PCG_SPLINE_DIM_ON_HORIZONTAL ? 0 : s.num_height_subdivisions);
    const Box in = r.box;
    const double half_x = 0.5 * (in.max.x - in.min.x) / planar;
    const double half_z = 0.5 * (in.max.z - in.min.z) / height;
    Box sub = in;
    sub.min = sub.min / v3(planar, 1, height);
    sub.max = sub.max / v3(planar, 1, height);
    const auto sign = [](double v) { return v > 0 ? 1.0 : (v < 0 ? -1.0 : 0.0); };
    const auto sq = [](double v) { return v * v; };

    for (int32_t k = 0; k < height && !w.failed; ++k) {
        const double z = in.min.z + half_z * (2 * k + 1);
        const double inner_z = height > 1 ? z - sign(z) * half_z : 0;
        const double outer_z = height > 1 ? z + sign(z) * half_z : 0;
        const double max_z = z >= 0 ? in.max.z : in.min.z;
        for (int32_t j = 0; j < planar && !w.failed; ++j) {
            const double x = in.min.x + half_x * (2 * j + 1);
            const double inner_x = planar > 1 ? x - sign(x) * half_x : 0;
            const double outer_x = planar > 1 ? x + sign(x) * half_x : 0;
            const double max_x = x >= 0 ? in.max.x : in.min.x;
            if (sq(inner_z / max_z) + sq(inner_x / max_x) >= 1.0 + kKindaSmall) continue;
            if (s.fill == AGES_PCG_SPLINE_FILL_EDGES_ONLY &&
                sq(outer_z / max_z) + sq(outer_x / max_x) < 1.0 - kKindaSmall)
                continue;

            const Vec3 offset = v3(x, 0, z);
            Xform at = r.transform;
            at.pos = xpoint(r.transform, offset);
            Point p;
            attrs->clear();
            if (!spatial_sample(w.source.spline, at, sub, &p, attrs)) continue;
            if (w.source.target) {
                Xform projected;
                if (!w.project(p.transform, box(p.bounds_min, p.bounds_max), &projected)) continue;
                p.transform = projected;
            }
            if (!w.inside_shape(p.transform, box(p.bounds_min, p.bounds_max))) continue;
            p.seed = w.seed(p.transform, offset, r.index);
            p.steepness = s.point_steepness;
            if (!step_attributes(w, r, attrs)) {
                w.failed = true;
                return;
            }
            w.push(p, attrs);
        }
    }
}

double turn(const Sample& from, const Sample& to)
{
    const Vec3 a = qrotate(from.transform.rot, v3(0, 1, 0));
    const Vec3 b = qrotate(to.transform.rot, v3(0, 1, 0));
    // Sine of the heading change, positive for a turn to the left.
    const double sine = dclamp(dot(cross(a, b), qrotate(from.transform.rot, v3(0, 0, 1))), -1, 1);
    return atan2_deg(sine, dsqrt(dmax(0.0, 1.0 - sine * sine))) / 90.0;
}

void sample_line(Sampler& w, int32_t seed)
{
    Stepper stepper;
    stepper.init(w.source.spline, *w.s, seed);
    if (stepper.done()) return;
    AttrRow attrs;
    attrs.init(w.source.spline->host);
    const auto emit = [&](const Sample& r) {
        if (w.s->dimension == AGES_PCG_SPLINE_DIM_ON_SPLINE) sample_on_spline(w, r, &attrs);
        else sample_volume_slice(w, r, &attrs);
    };

    Sample previous, current;
    stepper.step(&previous);
    const Sample first = previous;
    uint32_t steps = 1;
    while (!stepper.done() && !w.failed) {
        if (++steps > AGES_PCG_MAX_POINTS_PER_DATA) {
            w.failed = true;
            return;
        }
        stepper.step(&current);
        const double delta = turn(previous, current);
        previous.next_delta = delta;
        current.previous_delta = -delta;
        emit(previous);
        previous = current;
    }
    if (w.source.spline->closed) previous.next_delta = turn(previous, first);
    emit(previous);
}

/* ---- samples inside a closed spline -------------------------------------------- */
struct Plane {
    double x, y;
};

double distance_sq_to_segment(Vec3 p, Vec3 a, Vec3 b)
{
    const Vec3 ab = b - a;
    const double len = length_sq(ab);
    const double t = len > 0 ? dclamp(dot(p - a, ab) / len, 0, 1) : 0;
    return length_sq(p - (a + ab * t));
}

bool inside_polygon(const Vec3* poly, uint32_t n, Plane p)
{
    bool inside = false;
    for (uint32_t i = 0, j = n - 1; i < n; j = i++) {
        if ((poly[i].y > p.y) != (poly[j].y > p.y)) {
            const double x = poly[j].x + (p.y - poly[j].y) / (poly[i].y - poly[j].y) * (poly[i].x - poly[j].x);
            if (p.x < x) inside = !inside;
        }
    }
    return inside;
}

double orient(Plane a, Plane b, Plane c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

bool segments_cross(Plane a, Plane b, Plane c, Plane d)
{
    const double d1 = orient(c, d, a), d2 = orient(c, d, b), d3 = orient(a, b, c), d4 = orient(a, b, d);
    return ((d1 >= 0) != (d2 >= 0)) && ((d3 >= 0) != (d4 >= 0));
}

struct Edge {
    Vec3 a, b;
};

// Voronoi edges of the sites, in the plane and inside [lo, hi], that lie within
// the polygon of those sites without crossing it.
bool medial_axis(const Vec3* sites, uint32_t n, Plane lo, Plane hi, ages::Array<Edge>* out)
{
    for (uint32_t i = 0; i < n; ++i) {
        for (uint32_t j = i + 1; j < n; ++j) {
            const double dx = sites[j].x - sites[i].x, dy = sites[j].y - sites[i].y;
            const double len = dsqrt(dx * dx + dy * dy);
            if (len <= kKindaSmall) continue;
            const Plane mid = {(sites[i].x + sites[j].x) * 0.5, (sites[i].y + sites[j].y) * 0.5};
            const Plane dir = {-dy / len, dx / len};
            double t0 = -1e300, t1 = 1e300;
            const auto clip = [&](double a, double b) {  // a * t <= b
                if (a > kSmall) t1 = dmin(t1, b / a);
                else if (a < -kSmall) t0 = dmax(t0, b / a);
                else if (b < -kSmall) t1 = -1e300;
            };
            clip(dir.x, hi.x - mid.x);
            clip(-dir.x, mid.x - lo.x);
            clip(dir.y, hi.y - mid.y);
            clip(-dir.y, mid.y - lo.y);
            for (uint32_t k = 0; k < n && t0 < t1; ++k) {
                if (k == i || k == j) continue;
                const double ex = sites[k].x - sites[i].x, ey = sites[k].y - sites[i].y;
                // Closer to site i than to site k.
                const double rx = (sites[i].x + sites[k].x) * 0.5 - mid.x;
                const double ry = (sites[i].y + sites[k].y) * 0.5 - mid.y;
                clip(dir.x * ex + dir.y * ey, rx * ex + ry * ey);
            }
            if (!(t1 - t0 > kKindaSmall)) continue;
            const Plane a = {mid.x + dir.x * t0, mid.y + dir.y * t0};
            const Plane b = {mid.x + dir.x * t1, mid.y + dir.y * t1};
            bool crosses = false;
            for (uint32_t k = 0, m = n - 1; k < n && !crosses; m = k++)
                crosses = segments_cross(a, b, Plane{sites[m].x, sites[m].y}, Plane{sites[k].x, sites[k].y});
            if (crosses || !inside_polygon(sites, n, a)) continue;
            if (!out->push(Edge{v3(a.x, a.y, 0), v3(b.x, b.y, 0)})) return false;
        }
    }
    return true;
}

// Height weighted by inverse squared planar distance to the border samples.
double project_onto_interior(const ages::Array<Vec3>& border, Vec3 p)
{
    double sum_z = 0, sum_w = 0;
    for (uint32_t i = 0; i < border.size(); ++i) {
        const double dx = p.x - border[i].x, dy = p.y - border[i].y;
        const double d = dx * dx + dy * dy;
        if (d <= kSmall) return border[i].z;
        sum_w += 1.0 / d;
        sum_z += border[i].z / d;
    }
    return sum_w > kSmall * kSmall ? sum_z / sum_w : 0.0;
}

float eval_curve(const float* keys, uint32_t n, double t)
{
    if (t <= keys[0]) return keys[1];
    for (uint32_t i = 1; i < n; ++i) {
        if (t <= keys[i * 2]) {
            const double t0 = keys[(i - 1) * 2], span = keys[i * 2] - t0;
            const double f = span > 0 ? (t - t0) / span : 1.0;
            return float(dlerp(keys[(i - 1) * 2 + 1], keys[i * 2 + 1], f));
        }
    }
    return keys[(n - 1) * 2 + 1];
}

// Where the line x = `x` meets the polygon, counting a shared vertex once.
bool row_intersections(const Vec3* poly, uint32_t n, double x, ages::Array<double>* hits,
                       ages::Array<uint32_t>* seen)
{
    hits->clear();
    seen->clear();
    const auto add = [&](double y, int64_t vertex) {
        if (vertex >= 0) {
            for (uint32_t i = 0; i < seen->size(); ++i)
                if ((*seen)[i] == uint32_t(vertex)) return true;
            if (!seen->push(uint32_t(vertex))) return false;
        }
        return hits->push(y);
    };
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t j = (i + 1) % n;
        const double a = poly[i].x - x, b = poly[j].x - x;
        if (dabs(a) <= kKindaSmall && dabs(b) <= kKindaSmall) {  // along the row
            if (!add(poly[i].y, i) || !add(poly[j].y, j)) return false;
        } else if (dabs(a) <= kKindaSmall) {
            if (!add(poly[i].y, i)) return false;
        } else if (dabs(b) <= kKindaSmall) {
            if (!add(poly[j].y, j)) return false;
        } else if ((a < 0) != (b < 0)) {
            if (!add(poly[i].y + (poly[j].y - poly[i].y) * (a / (a - b)), -1)) return false;
        }
    }
    uint32_t count = hits->size();
    for (uint32_t i = 1; i < count; ++i) {  // few hits: insertion sort
        const double v = (*hits)[i];
        uint32_t k = i;
        for (; k > 0 && (*hits)[k - 1] > v; --k) (*hits)[k] = (*hits)[k - 1];
        (*hits)[k] = v;
    }
    return true;
}

void sample_interior(Sampler& w, int32_t)
{
    TaskCtx& ctx = *w.ctx;
    const ages_pcg_spline_sampler_settings& s = *w.s;
    const SplineData* sp = w.source.spline;
    if (!sp->closed) {
        warn(ctx, "interior sampling needs a closed spline");
        return;
    }
    const int32_t segments = int32_t(spline_segments(sp));
    if (segments < 2) return;

    const float* curve = nullptr;
    if (s.falloff_curve_keys) {
        curve = static_cast<const float*>(
            ctx.strings->data(s.falloff_curve_offset, uint64_t(s.falloff_curve_keys) * 2 * sizeof(float), 4));
        if (!curve) {
            w.failed = true;
            return;
        }
    }
    const bool polyline = s.treat_spline_as_polyline != 0;
    const bool falloff = curve != nullptr;
    const bool follow = s.interior_orientation == AGES_PCG_SPLINE_ORIENT_FOLLOW_CURVATURE;
    const bool find_key = follow || (falloff && !polyline);
    const bool project_surface = s.project_onto_surface != 0 || find_key;

    ages::Array<Vec3> border, sites;
    border.init(*ctx.host, AGES_MEM_TEMP);
    sites.init(*ctx.host, AGES_MEM_TEMP);
    const double total = spline_length(sp);
    if (polyline) {
        for (int32_t i = 0; i < segments; ++i)
            if (!border.push(spline_position(sp, i))) w.failed = true;
    } else if (s.interior_border_sample_spacing > 0) {
        const double count = total / s.interior_border_sample_spacing;
        if (count > 1e6) {
            warn(ctx, "interior_border_sample_spacing is too small for this spline");
            w.failed = true;
            return;
        }
        for (uint32_t i = 0; double(i) * s.interior_border_sample_spacing < total; ++i)
            if (!border.push(spline_position(
                    sp, spline_key_at_distance(sp, double(i) * s.interior_border_sample_spacing))))
                w.failed = true;
    } else {
        return;
    }
    if (w.failed || border.size() < 3) return;

    Vec3 lo = border[0], hi = border[0];
    for (uint32_t i = 0; i < border.size(); ++i) {
        lo = vmin(lo, border[i]);
        hi = vmax(hi, border[i]);
    }
    for (int32_t i = 0; i <= segments * 32; ++i) {  // the curve itself
        const Vec3 p = spline_position(sp, double(i) / 32);
        lo = vmin(lo, p);
        hi = vmax(hi, p);
    }

    ages::Array<Edge> medial;
    medial.init(*ctx.host, AGES_MEM_TEMP);
    Vec3 centroid = v3(0, 0, 0);
    if (falloff) {
        if (segments >= 4) {
            for (int32_t i = 0; i < segments; ++i) {
                Vec3 p = spline_position(sp, i);
                p.z = lo.z;
                if (!sites.push(p)) w.failed = true;
            }
            if (sites.size() > kMaxMedialSites)
                warn(ctx, "too many spline points for the interior falloff's medial axis");
            else if (!w.failed &&
                     !medial_axis(sites.data(), sites.size(), Plane{lo.x, lo.y}, Plane{hi.x, hi.y}, &medial))
                w.failed = true;
        } else {
            const Vec3 a = spline_position(sp, 0);
            const Vec3 b = segments == 3 ? spline_position(sp, 1)
                                         : spline_position(sp, key_at(sp, 0, 0.5 * units_per_cm(*ctx.space)));
            const Vec3 c = spline_position(sp, segments == 3 ? 2 : 1);
            centroid = (a + b + c) / 3.0;
        }
    }

    const double spacing = s.interior_sample_spacing;
    const double min_x = dceil(lo.x / spacing) * spacing, max_x = dfloor(hi.x / spacing) * spacing;
    const double rows = (max_x + kKindaSmall - min_x) / spacing;
    if (!(rows >= 0)) return;
    if (rows > double(AGES_PCG_MAX_POINTS_PER_DATA) ||
        (hi.y - lo.y) / spacing > double(AGES_PCG_MAX_POINTS_PER_DATA)) {
        w.failed = true;
        return;
    }
    const double half = double(s.interior_border_sample_spacing) * 0.5;
    const Box point_box = box(v3s(-half), v3s(half));
    const Box shape_box = box(v3s(-spacing / 2), v3s(spacing / 2));
    const Vec3 extent = (hi - lo) * 0.5 * vabs(sp->transform.scale);
    const double max_dimension = dmax(extent.x, extent.y) * 2.0;

    ages::Array<double> hits;
    ages::Array<uint32_t> seen;
    hits.init(*ctx.host, AGES_MEM_TEMP);
    seen.init(*ctx.host, AGES_MEM_TEMP);
    int32_t sample_index = 0;
    uint64_t visited = 0;
    bool bad_row = false;
    for (uint32_t row = 0; double(row) <= rows && !w.failed; ++row) {
        const double x = min_x + double(row) * spacing;
        if (!row_intersections(border.data(), border.size(), x, &hits, &seen)) {
            w.failed = true;
            return;
        }
        if (hits.size() % 2) {
            bad_row = true;
            continue;
        }
        for (uint32_t range = 0; range < hits.size() && !w.failed; range += 2) {
            const double min_y = dceil(hits[range] / spacing) * spacing;
            const double max_y = dfloor(hits[range + 1] / spacing) * spacing;
            if (max_y - min_y < spacing) continue;
            for (uint32_t col = 0; min_y + double(col) * spacing < max_y + kKindaSmall; ++col) {
                if (++visited > AGES_PCG_MAX_POINTS_PER_DATA) {
                    w.failed = true;
                    return;
                }
                const Vec3 flat = v3(x, min_y + double(col) * spacing, lo.z);
                Vec3 surface = flat;
                if (project_surface) surface.z = project_onto_interior(border, flat);
                const double key = find_key ? spline_nearest_key(sp, xpoint(sp->transform, surface)) : 0.0;
                const Vec3 local = s.project_onto_surface ? surface : flat;

                Xform at;
                at.pos = xpoint(sp->transform, local);
                at.rot = follow ? spline_transform(sp, key).rot : sp->transform.rot;
                at.scale = sp->transform.scale;

                float density = 1.0f;
                if (falloff) {
                    const Vec3 planar = v3(flat.x, flat.y, 0);
                    double smallest = max_dimension * max_dimension;
                    if (medial.size()) {
                        for (uint32_t e = 0; e < medial.size(); ++e)
                            smallest = dmin(smallest, distance_sq_to_segment(planar, medial[e].a, medial[e].b));
                    } else if (segments == 2 || segments == 3) {
                        smallest = length_sq(planar - v3(centroid.x, centroid.y, 0));
                    }
                    const double to_axis = dsqrt(smallest);
                    double to_spline;
                    if (polyline) {
                        double best = max_dimension * max_dimension;
                        for (uint32_t i = 0; i < border.size(); ++i)
                            best = dmin(best, distance_sq_to_segment(surface, border[i],
                                                                     border[(i + 1) % border.size()]));
                        to_spline = dsqrt(best);
                    } else {
                        const Vec3 nearest = spline_position(sp, key);
                        to_spline = length(planar - v3(nearest.x, nearest.y, 0));
                    }
                    density = eval_curve(curve, s.falloff_curve_keys,
                                         to_axis / (to_axis + to_spline + kKindaSmall));
                }

                if (w.source.target) {
                    Xform projected;
                    if (!w.project(at, point_box, &projected)) continue;
                    at = projected;
                }
                if (!w.inside_shape(at, shape_box)) continue;

                Point p = default_point();
                p.transform = at;
                p.bounds_min = point_box.min;
                p.bounds_max = point_box.max;
                p.steepness = s.point_steepness;
                p.density = density;
                p.seed = w.seed(at, local, ++sample_index);
                w.push(p, nullptr);
                if (w.failed) return;
            }
        }
    }
    if (bad_row) warn(ctx, "some rows of the spline interior could not be sampled; check for overlapping points");
}

/* ---- the node ---------------------------------------------------------------- */
// Requested attributes exist even when no point is produced.
bool create_columns(const Sampler& w)
{
    const ages_pcg_spline_sampler_settings& s = *w.s;
    const uint32_t flags = s.compute_flags;
    const auto add = [&](uint32_t flag, uint32_t name, const char* fallback, int32_t type) {
        if (!(flags & flag)) return true;
        const uint32_t id = w.name(name, fallback);
        return w.out->elements.find(id) >= 0 || w.out->elements.create(id, type, value_default(type)) >= 0;
    };
    return add(AGES_PCG_SPLINE_OUT_DIRECTION_DELTA, s.direction_delta_name, "NextDirectionDelta", AGES_PCG_ATTR_F64) &&
           add(AGES_PCG_SPLINE_OUT_CURVATURE, s.curvature_name, "Curvature", AGES_PCG_ATTR_F64) &&
           add(AGES_PCG_SPLINE_OUT_SEGMENT_INDEX, s.segment_index_name, "SegmentIndex", AGES_PCG_ATTR_I32) &&
           (s.mode != AGES_PCG_SPLINE_MODE_SUBDIVISION ||
            add(AGES_PCG_SPLINE_OUT_SUBSEGMENT, s.subsegment_index_name, "SubsegmentIndex", AGES_PCG_ATTR_I32)) &&
           add(AGES_PCG_SPLINE_OUT_TANGENTS, s.arrive_tangent_name, "ArriveTangent", AGES_PCG_ATTR_VEC3) &&
           add(AGES_PCG_SPLINE_OUT_TANGENTS, s.leave_tangent_name, "LeaveTangent", AGES_PCG_ATTR_VEC3) &&
           add(AGES_PCG_SPLINE_OUT_ALPHA, s.alpha_name, "Alpha", AGES_PCG_ATTR_F64) &&
           add(AGES_PCG_SPLINE_OUT_DISTANCE, s.distance_name, "Distance", AGES_PCG_ATTR_F64) &&
           add(AGES_PCG_SPLINE_OUT_INPUT_KEY, s.input_key_name, "InputKey", AGES_PCG_ATTR_F32);
}

Step run(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_spline_sampler_settings>(ctx);
    for (uint32_t i = 0; i < item_count(ctx, IN_SPLINE); ++i) {
        const Data* d = item(ctx, IN_SPLINE, i);
        Sampler w = {};
        w.ctx = &ctx;
        w.s = &s;
        w.frame = frame_of(ctx);
        if (!find_spline(d, &w.source)) {
            warn(ctx, "input is not a spline and was skipped");
            continue;
        }
        if (w.source.target && !spatial_samplable(w.source.target)) {
            warn(ctx, "cannot project onto a host surface; the spline is sampled unprojected");
            w.source.target = nullptr;
        }
        w.out = point_data_new(*ctx.host, w.frame);
        if (!w.out) return out_of_memory(ctx);
        if (!data_inherit(w.out, as_pcg(d)) || !create_columns(w)) {
            data_free(w.out);
            return out_of_memory(ctx);
        }
        w.out->seed_quantum = w.source.spline->seed_quantum;
        if (!w.source.spline->control.empty()) {
            if (s.dimension == AGES_PCG_SPLINE_DIM_ON_INTERIOR) sample_interior(w, ctx.seed);
            else sample_line(w, ctx.seed);
        }
        if (w.failed) {
            data_free(w.out);
            return fail(ctx, "spline sampling ran out of memory or needs too many points");
        }
        w.out->points.compact();
        if (!publish(ctx, 0, w.out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_spline_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_SPLINE_SAMPLER, "SplineSampler", NODE_USES_SEED, kPins);
    k.settings_size = sizeof kDefaults;
    k.default_settings = &kDefaults;
    k.validate = &validate;
    k.run_slice = &run;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
