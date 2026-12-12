// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The character query provider (DESIGN section 5.5): the move system's query
// semantics over the query front end. The query function is RANGE-safe; the
// registry is MAIN only.
#include "query.hpp"

#include <string.h>

#include "ages/core/array.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace phys {

namespace {

constexpr uint32_t kKnownCqFlags = AGES_PHYS_CQ_IGNORE_SELF | AGES_PHYS_CQ_MOVING_BASES | AGES_PHYS_CQ_COMPLEX |
                                   AGES_PHYS_CQ_NAV_FROM_GEOMETRY;
constexpr Real kClipSlack = Real(1.e-2);   // cm
constexpr Real kMinSweep = Real(1.e-4);    // cm: shorter sweeps are overlap tests

bool finite(float v) { return __builtin_isfinite(v); }
bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
Real max_r(Real a, Real b) { return a > b ? a : b; }
Real min_r(Real a, Real b) { return a < b ? a : b; }
Real abs_r(Real a) { return a < 0 ? -a : a; }
Vec3 abs_v(const ages_vec3& v) { return Vec3(abs_r(v.x), abs_r(v.y), abs_r(v.z)); }

// A blocking candidate with what a char hit needs.
struct Candidate {
    CandidateHit hit;
    uint64_t user_data;
    uint32_t slot;
    uint32_t shape;
    uint32_t flags;
    int32_t body_type;
    float walkable_slope_cos;
    uint64_t body_user;
};

// Initial overlaps order: deepest first, then body, then shape.
bool deeper(const Candidate& a, const Candidate& b)
{
    if (a.hit.depth != b.hit.depth) return a.hit.depth > b.hit.depth;
    if (a.slot != b.slot) return a.slot < b.slot;
    return a.shape < b.shape;
}
bool closer(const Candidate& a, const Candidate& b)
{
    if (a.hit.distance != b.hit.distance) return a.hit.distance < b.hit.distance;
    if (a.slot != b.slot) return a.slot < b.slot;
    return a.shape < b.shape;
}

// The trace-channel rule; probes never block.
bool blocks(const QueryShape& s, uint32_t cq_flags, const ages_phys_char_query& q)
{
    if (!(s.flags & AGES_PHYS_SHAPE_QUERY) || (s.flags & AGES_PHYS_SHAPE_PROBE)) return false;
    if (s.flags & AGES_PHYS_SHAPE_COMPLEX) {
        if (!(cq_flags & AGES_PHYS_CQ_COMPLEX)) return false;
    } else if ((cq_flags & AGES_PHYS_CQ_COMPLEX) && s.body_has_complex) {
        return false;
    }
    // A character with user 0 has no body of its own to skip.
    if ((cq_flags & AGES_PHYS_CQ_IGNORE_SELF) && q.user != 0 && s.body_user == q.user) return false;
    return (s.block_mask >> q.channel) & 1;
}

Candidate candidate_of(const QueryShape& s, uint64_t user_data, const CandidateHit& hit)
{
    return Candidate{hit,
                     user_data,
                     uint32_t(s.body.id) - 1u,
                     s.shape_index,
                     s.flags,
                     s.body_type,
                     s.walkable_slope_cos,
                     s.body_user};
}

// Fill one output hit. `start` and `delta` are the host-unit path.
void fill_hit(const QueryScene& scene, uint32_t cq_flags, const ages_phys_char_query& q, const Candidate& c,
              Real length, ages_phys_char_hit& out)
{
    const Units& u = scene.units;
    const Real distance = c.hit.initial ? 0 : c.hit.distance;
    const float time = length > 0 ? float(min_r(max_r(distance / length, 0), 1)) : 0.0f;
    const ages_vec3 delta = {q.end.x - q.start.x, q.end.y - q.start.y, q.end.z - q.start.z};

    out.flags = AGES_PHYS_CHAR_HIT_BLOCKING;
    if (c.hit.initial) {
        out.flags |= AGES_PHYS_CHAR_HIT_START_PENETRATING;
        out.penetration_depth = u.length_out(c.hit.depth);
    }
    if (c.flags & AGES_PHYS_SHAPE_NO_STEP_UP) out.flags |= AGES_PHYS_CHAR_HIT_NO_STEP_UP;
    if (c.flags & AGES_PHYS_SHAPE_SLOPE_OVERRIDE) {
        out.flags |= AGES_PHYS_CHAR_HIT_SLOPE_OVERRIDE;
        out.walkable_slope_cos = c.walkable_slope_cos;
    }
    out.time = time;
    out.distance = u.length_out(distance);
    out.location = ages_vec3{q.start.x + delta.x * time, q.start.y + delta.y * time, q.start.z + delta.z * time};
    out.normal = Units::dir_out(c.hit.normal);
    out.impact_point = u.vec_out(c.hit.position);
    const bool has_face = Vec3::dot(c.hit.face_normal, c.hit.face_normal) > Real(0.5);
    out.impact_normal = Units::dir_out(has_face ? c.hit.face_normal : c.hit.normal);
    out.surface = scene.surface(scene.user, c.user_data, c.shape, c.hit.face_index);
    if (c.body_type != AGES_PHYS_BODY_STATIC) {
        out.body = c.body_user;
        if ((cq_flags & AGES_PHYS_CQ_MOVING_BASES) && c.body_user != 0) {
            out.flags |= AGES_PHYS_CHAR_HIT_DYNAMIC_BODY;
        }
    }
}

// Closest blocking hit of a ray from `from` along `dir`.
bool closest_ray(const QueryScene& scene, uint32_t cq_flags, const ages_phys_char_query& q, const Vec3& from,
                 const Vec3& dir, Real length, Candidate& best)
{
    QueryProbe probe = {};
    probe.kind = AGES_PHYS_QUERY_RAY;
    probe.tm.translation = from;
    probe.dir = dir;
    probe.length = length;
    bool found = false;
    query_walk(scene, probe, [&](uint64_t user_data, Real* clip) -> bool {
        return query_shapes(scene, user_data, [&](const QueryShape& s) -> bool {
            if (!blocks(s, cq_flags, q)) return true;
            CandidateHit hit;
            if (!query_narrow(probe, s, probe.length, hit)) return true;
            const Candidate c = candidate_of(s, user_data, hit);
            if (!found || closer(c, best)) {
                found = true;
                best = c;
                *clip = min_r(*clip, max_r(hit.distance, 0) + kClipSlack);
            }
            return true;
        });
    });
    return found;
}

bool run_one(const QueryScene& scene, uint32_t cq_flags, const ages_phys_char_query& q,
             ages_phys_char_query_result& out)
{
    const Units& u = scene.units;
    const ages_space& space = *scene.space;
    if (q.channel >= AGES_PHYS_MAX_CHANNELS || !finite(q.start)) return false;
    const Vec3 start = u.vec_in(q.start);

    if (q.kind == AGES_PHYS_CHAR_QUERY_NAV_PROJECT) {
        if (!(cq_flags & AGES_PHYS_CQ_NAV_FROM_GEOMETRY)) return true;
        if (!finite(q.box_half)) return false;
        const Real extent = u.length_in(q.box_half.y);
        if (!(extent > 0)) return true;
        const Vec3 up = Units::dir_in(space.up);
        Candidate best;
        if (closest_ray(scene, cq_flags, q, start + up * extent, -up, extent * 2, best)) {
            out.flags = AGES_PHYS_CHAR_RESULT_NAV_FOUND;
            out.hit_count = 1;
            fill_hit(scene, cq_flags, q, best, extent * 2, out.hits[0]);
            // The projected point, not a point along start -> end.
            out.hits[0].location = u.vec_out(best.hit.position);
        }
        return true;
    }

    const bool uses_end = q.kind != AGES_PHYS_CHAR_QUERY_OVERLAP;
    if (uses_end && !finite(q.end)) return false;
    Vec3 delta = uses_end ? u.vec_in(q.end) - start : Vec3();
    const Real length = delta.size();
    const Vec3 dir = length > kMinSweep ? delta / length : Vec3();

    if (q.kind == AGES_PHYS_CHAR_QUERY_LINE) {
        if (!(length > kMinSweep)) return true;
        Candidate best;
        if (closest_ray(scene, cq_flags, q, start, dir, length, best)) {
            out.hit_count = 1;
            fill_hit(scene, cq_flags, q, best, length, out.hits[0]);
            if (!best.hit.initial) out.hits[0].location = u.vec_out(best.hit.position);
        }
        return true;
    }

    if (q.kind != AGES_PHYS_CHAR_QUERY_SWEEP_CAPSULE && q.kind != AGES_PHYS_CHAR_QUERY_SWEEP_BOX &&
        q.kind != AGES_PHYS_CHAR_QUERY_OVERLAP) {
        return false;
    }

    const ages_quat& r = q.rotation;
    if (!(finite(r.x) && finite(r.y) && finite(r.z) && finite(r.w))) return false;
    const float norm = r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w;
    if (!(norm > 0.998f && norm < 1.002f)) return false;

    QueryProbe probe = {};
    probe.tm.translation = start;
    probe.tm.rotation = Units::rot_in(r);
    probe.dir = dir;
    probe.length = length;
    probe.mtd = true;
    const bool overlap = q.kind == AGES_PHYS_CHAR_QUERY_OVERLAP;
    probe.kind = !overlap && length > kMinSweep ? AGES_PHYS_QUERY_SWEEP : AGES_PHYS_QUERY_OVERLAP;

    if (q.kind == AGES_PHYS_CHAR_QUERY_SWEEP_BOX) {
        // box_half is along the shape's right, up and forward (axis-aligned bases).
        if (!finite(q.box_half)) return false;
        const Vec3 half = abs_v(space.right) * u.length_in(q.box_half.x) +
                          abs_v(space.up) * u.length_in(q.box_half.y) +
                          abs_v(space.forward) * u.length_in(q.box_half.z);
        if (!query_geom_box(half, 0, probe.geom)) return false;
    } else {
        if (!finite(q.radius) || !finite(q.half_height) || !(q.radius > 0)) return false;
        const Real radius = u.length_in(q.radius);
        const Real segment = max_r(u.length_in(q.half_height) - radius, 0);
        const Vec3 axis = Units::dir_in(space.up) * segment;
        if (segment > kMinSweep ? !query_geom_capsule(-axis, axis, radius, probe.geom)
                                : !query_geom_sphere(radius, probe.geom)) {
            return false;
        }
    }

    constexpr uint32_t kMax = AGES_PHYS_CHAR_MAX_HITS;
    Candidate initial[kMax];
    uint32_t initial_kept = 0;
    uint32_t initial_total = 0;
    Candidate first;
    bool has_first = false;
    bool blocked = false;

    query_walk(scene, probe, [&](uint64_t user_data, Real* clip) -> bool {
        return query_shapes(scene, user_data, [&](const QueryShape& s) -> bool {
            if (!blocks(s, cq_flags, q)) return true;
            CandidateHit hit;
            if (!query_narrow(probe, s, probe.length, hit)) return true;
            if (overlap) {
                blocked = true;
                return false;
            }
            const Candidate c = candidate_of(s, user_data, hit);
            if (hit.initial) {
                ++initial_total;
                uint32_t at = initial_kept;
                while (at && deeper(c, initial[at - 1])) --at;
                if (at < kMax) {
                    for (uint32_t i = initial_kept < kMax ? initial_kept : kMax - 1; i > at; --i) {
                        initial[i] = initial[i - 1];
                    }
                    initial[at] = c;
                    if (initial_kept < kMax) ++initial_kept;
                }
            } else if (!has_first || closer(c, first)) {
                has_first = true;
                first = c;
                *clip = min_r(*clip, hit.distance + kClipSlack);
            }
            return true;
        });
    });

    if (overlap) {
        if (blocked) out.flags = AGES_PHYS_CHAR_RESULT_OVERLAP_BLOCKED;
        return true;
    }
    uint32_t n = 0;
    for (; n < initial_kept; ++n) fill_hit(scene, cq_flags, q, initial[n], length, out.hits[n]);
    if (has_first && n < kMax) fill_hit(scene, cq_flags, q, first, length, out.hits[n++]);
    out.hit_count = n;
    if (initial_total + (has_first ? 1u : 0u) > kMax) out.flags |= AGES_PHYS_CHAR_RESULT_TRUNCATED;
    return true;
}

// --- provider records ------------------------------------------------------------

// Records are 64-byte aligned: the low bits of `user` carry the record's generation,
// so a provider that outlived its release stays stale after the record is reused.
constexpr uintptr_t kGenerationMask = 63;

struct alignas(64) Record {
    const World* world;   // null while free
    uint32_t flags;
    uint32_t generation;
};

}  // namespace

ages_result char_query_run(const QueryScene& scene, uint32_t config_flags, const ages_phys_char_query* queries,
                           uint32_t count, ages_phys_char_query_result* out_results)
{
    if (count && (!queries || !out_results)) return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        ages_phys_char_query_result& out = out_results[i];
        memset(&out, 0, sizeof(out));
        if (!run_one(scene, config_flags, queries[i], out)) {
            memset(&out, 0, sizeof(out));
            result = AGES_ERR_INVALID_ARG;
        }
    }
    return result;
}

struct CharQueryRegistry {
    Host host;
    Array<Record*> records;
    Array<Record*> released;   // oldest first
};

namespace {

ages_result AGES_CALL char_query_entry(void* user, const ages_phys_char_query* queries, uint32_t count,
                                       ages_phys_char_query_result* out_results)
{
    const uintptr_t bits = reinterpret_cast<uintptr_t>(user);
    const Record* record = reinterpret_cast<const Record*>(bits & ~kGenerationMask);
    QueryScene scene;
    if (!record || !record->world || (record->generation & kGenerationMask) != (bits & kGenerationMask) ||
        !query_scene_of(*record->world, scene)) {
        if (out_results && count) memset(out_results, 0, size_t(count) * sizeof(*out_results));
        return AGES_ERR_INVALID_HANDLE;
    }
    return char_query_run(scene, record->flags, queries, count, out_results);
}

Record* find_record(CharQueryRegistry& registry, const World& world)
{
    for (uint32_t i = 0; i < registry.records.size(); ++i) {
        if (registry.records[i]->world == &world) return registry.records[i];
    }
    return nullptr;
}

}  // namespace

CharQueryRegistry* char_query_registry_new(const ages_host_api* host)
{
    CharQueryRegistry* registry = Host(host).create<CharQueryRegistry>();
    if (!registry) return nullptr;
    registry->host = Host(host);
    registry->records.init(registry->host);
    registry->released.init(registry->host);
    return registry;
}

void char_query_registry_delete(CharQueryRegistry* registry)
{
    if (!registry) return;
    const Host host = registry->host;
    for (uint32_t i = 0; i < registry->records.size(); ++i) host.free(registry->records[i]);
    host.destroy(registry);
}

void char_query_world_destroyed(CharQueryRegistry& registry, const World& world)
{
    Record* record = find_record(registry, world);
    if (!record) return;
    record->world = nullptr;
    ++record->generation;
    // Capacity was reserved when the record was made, so this cannot fail.
    registry.released.push(record);
}

ages_result char_query_provider(CharQueryRegistry& registry, World& world, ages_phys_world world_id,
                                const ages_phys_char_query_config* config, ages_phys_char_provider* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->user = nullptr;
    out->query = nullptr;
    if (!config) {
        char_query_world_destroyed(registry, world);
        return AGES_OK;
    }
    if (config->size < sizeof(*config) || config->version != AGES_PHYS_CHAR_QUERY_CONFIG_VERSION) {
        return AGES_ERR_VERSION;
    }
    if ((config->flags & ~kKnownCqFlags) != 0 || config->world.id != world_id.id) return AGES_ERR_INVALID_ARG;

    Record* record = find_record(registry, world);
    if (!record) {
        if (!registry.released.empty()) {
            record = registry.released[0];
            registry.released.remove_at(0);
        } else {
            if (!registry.records.reserve(registry.records.size() + 1) ||
                !registry.released.reserve(registry.records.size() + 1)) {
                return AGES_ERR_OUT_OF_MEMORY;
            }
            record = registry.host.alloc<Record>(1, AGES_MEM_STATE);
            if (!record) return AGES_ERR_OUT_OF_MEMORY;
            record->generation = 0;
            registry.records.push(record);
        }
        record->world = &world;
    }
    record->flags = config->flags;
    out->user = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(record) |
                                        (record->generation & kGenerationMask));
    out->query = char_query_entry;
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
