// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// See stub_nodes.hpp. Also built into the swap test's libraries, so no C++
// standard library here.
#include "stub_nodes.hpp"

#include "src/util.hpp"

namespace ages {
namespace pcg {
namespace {

// ---- point data ---------------------------------------------------------------
struct StubPoints : Data {
    ages::Array<ages_pcg_point> points;
    explicit StubPoints(ages::Host h) : Data(), points(h) {}
};
const StubPoints* as_points(const Data* d) { return static_cast<const StubPoints*>(d); }

void points_destroy(Data* d, ages::Host& host) { host.destroy(static_cast<StubPoints*>(d)); }
uint64_t points_memory(const Data* d)
{
    return sizeof(StubPoints) + uint64_t(as_points(d)->points.size()) * sizeof(ages_pcg_point);
}
uint64_t points_count(const Data* d) { return as_points(d)->points.size(); }
uint32_t points_crc(const Data* d)
{
    const StubPoints* p = as_points(d);
    Hasher h;
    h.bytes(p->points.data(), uint64_t(p->points.size()) * sizeof(ages_pcg_point));
    return crc_from(h.value());
}
ages_pcg_dbox points_bounds(const Data* d)
{
    ages_pcg_dbox box = empty_box();
    for (const ages_pcg_point& p : as_points(d)->points) {
        box.min = vmin(box.min, p.transform.pos);
        box.max = vmax(box.max, p.transform.pos);
    }
    return box;
}
ages_result points_attributes(const Data*, ages_pcg_attr_info* out, uint32_t cap, uint32_t* n)
{
    *n = 1;
    if (cap < 1) return AGES_ERR_BUFFER_TOO_SMALL;
    out[0] = ages_pcg_attr_info{stub_id("Density"), AGES_PCG_ATTR_F32, AGES_PCG_DOMAIN_ELEMENTS, 0};
    return AGES_OK;
}
ages_result points_read(const Data* d, uint64_t first, ages_pcg_point* out, uint32_t cap, uint32_t* n)
{
    const StubPoints* p = as_points(d);
    *n = 0;
    for (uint64_t i = first; i < p->points.size() && *n < cap; ++i) out[(*n)++] = p->points[uint32_t(i)];
    return AGES_OK;
}
ages_result points_values(const Data* d, uint32_t name, int32_t, uint64_t first, ages_view out, uint32_t* n)
{
    const StubPoints* p = as_points(d);
    *n = 0;
    if (name != stub_id("Density")) return AGES_ERR_NOT_FOUND;
    for (uint64_t i = first; i < p->points.size() && *n < out.count; ++i, ++*n)
        memcpy(static_cast<uint8_t*>(out.data) + uint64_t(*n) * out.stride, &p->points[uint32_t(i)].density, 4);
    return AGES_OK;
}
const DataVTable kPointsVT = {AGES_PCG_DATA_POINT, points_destroy,    points_memory, points_count, points_crc,
                              points_bounds,       points_attributes, points_read,   points_values};

StubPoints* new_points(ages::Host host)
{
    StubPoints* p = host.create<StubPoints>(host);
    if (p) p->vt = &kPointsVT;
    return p;
}

ages_pcg_point make_point(dvec3 pos, float density, int32_t seed)
{
    ages_pcg_point p = {};
    p.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
    p.transform.pos = pos;
    p.transform.scale = v3(1, 1, 1);
    p.bounds_min = v3(-0.5, -0.5, -0.5);
    p.bounds_max = v3(0.5, 0.5, 0.5);
    p.color[0] = p.color[1] = p.color[2] = p.color[3] = 1;
    p.density = density;
    p.steepness = 0.5f;
    p.seed = seed;
    return p;
}

// ---- other data: a box and a content hash -----------------------------------------
struct StubShape : Data {
    DataVTable table;
    ages_pcg_dbox box;
    uint64_t hash;
    uint64_t elements;
};
const StubShape* as_shape(const Data* d) { return static_cast<const StubShape*>(d); }
void shape_destroy(Data* d, ages::Host& host) { host.destroy(static_cast<StubShape*>(d)); }
uint64_t shape_memory(const Data*) { return sizeof(StubShape); }
uint64_t shape_count(const Data* d) { return as_shape(d)->elements; }
uint32_t shape_crc(const Data* d) { return crc_from(as_shape(d)->hash); }
ages_pcg_dbox shape_bounds(const Data* d) { return as_shape(d)->box; }

StubShape* new_shape(ages::Host host, uint32_t kind, const ages_pcg_dbox& box, uint64_t hash, uint64_t elements)
{
    StubShape* s = host.create<StubShape>();
    if (!s) return nullptr;
    s->table = DataVTable{kind,    shape_destroy, shape_memory, shape_count, shape_crc, shape_bounds,
                          nullptr, nullptr,       nullptr};
    s->vt = &s->table;
    s->box = box;
    s->hash = hash;
    s->elements = elements;
    return s;
}

// ---- source constructors -------------------------------------------------------------
ages_result finish_shape(const SourceBuild& b, uint32_t kind, const ages_pcg_dbox& box, uint64_t hash,
                         uint64_t elements, Data** out)
{
    StubShape* s = new_shape(*b.host, kind, box, hash, elements);
    if (!s) return AGES_ERR_OUT_OF_MEMORY;
    *out = s;
    return AGES_OK;
}

ages_result make_volume(const SourceBuild& b, const ages_pcg_volume_desc& d, Data** out)
{
    if (!finite3(d.half_extents)) return AGES_ERR_INVALID_ARG;
    const dbox local = {scale(d.half_extents, -1), d.half_extents};
    Hasher h;
    h.bytes(&b.transform, sizeof b.transform);
    h.bytes(&d.half_extents, sizeof d.half_extents);
    h.bytes(&d.steepness, sizeof d.steepness);
    return finish_shape(b, AGES_PCG_DATA_VOLUME, transform_box(b.transform, local), h.value(), 1, out);
}

ages_result make_heightfield(const SourceBuild& b, const ages_pcg_heightfield_desc& d, Data** out)
{
    const uint64_t count = uint64_t(d.samples_x) * d.samples_y;
    if (!d.heights.data || d.heights.count < count || d.heights.stride < 4 || count > (1u << 24))
        return AGES_ERR_INVALID_ARG;
    double lo = 1e300, hi = -1e300;
    Hasher h;
    for (uint64_t i = 0; i < count; ++i) {
        float v;
        memcpy(&v, static_cast<const uint8_t*>(d.heights.data) + i * d.heights.stride, 4);
        h.bytes(&v, 4);
        lo = v * d.height_scale < lo ? v * d.height_scale : lo;
        hi = v * d.height_scale > hi ? v * d.height_scale : hi;
    }
    h.bytes(&b.transform, sizeof b.transform);
    const dvec3 corner = add(scale(widen(b.space->right), d.spacing_x * (d.samples_x - 1)),
                             scale(widen(b.space->forward), d.spacing_y * (d.samples_y - 1)));
    const dvec3 low = scale(widen(b.space->up), lo), high = add(corner, scale(widen(b.space->up), hi));
    const dbox local = {vmin(low, high), vmax(low, high)};
    return finish_shape(b, AGES_PCG_DATA_HEIGHTFIELD, transform_box(b.transform, local), h.value(), count, out);
}

ages_result make_source_points(const SourceBuild& b, const ages_pcg_points_desc& d, Data** out)
{
    if (d.points.count && (!d.points.data || d.points.stride < sizeof(ages_pcg_point) || d.points.count > (1u << 20)))
        return AGES_ERR_INVALID_ARG;
    StubPoints* p = new_points(*b.host);
    if (!p || !p->points.resize(uint32_t(d.points.count))) {
        if (p) b.host->destroy(p);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < p->points.size(); ++i)
        memcpy(&p->points[i], static_cast<const uint8_t*>(d.points.data) + uint64_t(i) * d.points.stride,
               sizeof(ages_pcg_point));
    *out = p;
    return AGES_OK;
}

ages_result make_params(const SourceBuild& b, const ages_pcg_params_desc& d, Data** out)
{
    if (d.column_count && !d.columns) return AGES_ERR_INVALID_ARG;
    Hasher h;
    h.u32(d.column_count);
    return finish_shape(b, AGES_PCG_DATA_PARAM, empty_box(), h.value(), d.column_count, out);
}

// ---- nodes ----------------------------------------------------------------------------
uint32_t input_point_count(const TaskCtx& ctx)
{
    uint64_t n = 0;
    for (uint32_t p = 0; p < ctx.input_count; ++p)
        for (uint32_t i = 0; i < ctx.inputs[p].count; ++i)
            if (ctx.inputs[p].items[i]->vt == &kPointsVT) n += points_count(ctx.inputs[p].items[i]);
    return n > 65536 ? 65536u : uint32_t(n);
}

bool append_points(const TaskCtx& ctx, StubPoints* out)
{
    for (uint32_t p = 0; p < ctx.input_count; ++p)
        for (uint32_t i = 0; i < ctx.inputs[p].count; ++i) {
            const Data* d = ctx.inputs[p].items[i];
            if (d->vt == &kPointsVT && out->points.size() < 65536 &&
                !out->points.append(as_points(d)->points.data(), as_points(d)->points.size()))
                return false;
        }
    return true;
}

Step publish_points(TaskCtx& ctx, StubPoints* p, uint32_t pin = 0)
{
    if (ctx.out->publish(pin, p)) return Step::Done;
    if (p) ctx.host->destroy(p);
    return Step::Error;
}

void forward_inputs(TaskCtx& ctx, uint32_t out_pin)
{
    for (uint32_t i = 0; i < ctx.inputs[0].count; ++i) ctx.out->publish(out_pin, ctx.inputs[0].items[i]);
}

Step input_finish(TaskCtx& ctx)
{
    StubShape* s = new_shape(*ctx.host, AGES_PCG_DATA_VOLUME, ctx.cell->bounds, 0, 1);
    if (ctx.out->publish(0, s)) return Step::Done;
    if (s) ctx.host->destroy(s);
    return Step::Error;
}

Step sources_finish(TaskCtx& ctx)
{
    const auto* s = static_cast<const ages_pcg_get_sources_settings*>(ctx.settings);
    const uint32_t tags = s->tag_count < AGES_PCG_MAX_SOURCE_TAGS ? s->tag_count : AGES_PCG_MAX_SOURCE_TAGS;
    for (uint32_t i = 0; i < ctx.cell->source_count; ++i) {
        Data* d = ctx.cell->sources[i].data;
        if (!(d->vt->kind & s->kind_mask)) continue;
        uint32_t found = 0;
        for (uint32_t k = 0; k < tags; ++k) found += d->tags.has(s->tags[k]) ? 1u : 0u;
        if ((s->tag_mode == AGES_PCG_TAGS_ALL && found != tags) ||
            (s->tag_mode == AGES_PCG_TAGS_ANY && tags && !found))
            continue;
        ctx.out->publish(0, d);
    }
    return Step::Done;
}

Step param_finish(TaskCtx& ctx)
{
    const auto* s = static_cast<const ages_pcg_get_param_settings*>(ctx.settings);
    int32_t value = 0;
    for (uint32_t i = 0; i < ctx.cell->param_count; ++i)
        if (ctx.cell->params[i].name_id == s->param_name && ctx.cell->params[i].type == AGES_PCG_ATTR_I32)
            memcpy(&value, ctx.cell->params[i].value, 4);
    StubPoints* p = new_points(*ctx.host);
    if (!p) return Step::Error;
    for (int32_t i = 0; i < value && i < 1024; ++i)
        p->points.push(make_point(ctx.cell->bounds.min, 1.0f, i));
    return publish_points(ctx, p);
}

// EMIT: prepare allocates, slices fill their own range, finish publishes.
struct EmitState : TaskState {
    StubPoints* points;
};
void emit_state_destroy(TaskState* base, ages::Host& host)
{
    EmitState* s = static_cast<EmitState*>(base);
    if (s->points) host.destroy(s->points);
    host.destroy(s);
}
Step emit_prepare(TaskCtx& ctx)
{
    const auto* s = static_cast<const StubEmit*>(ctx.settings);
    const uint32_t count = s->count < 4096 ? s->count : 4096;
    EmitState* state = ctx.host->create<EmitState>();
    if (!state) return Step::Error;
    state->destroy = emit_state_destroy;
    state->points = new_points(*ctx.host);
    ctx.task_state = static_cast<TaskState*>(state);
    if (!state->points || !state->points->points.resize(count)) return Step::Error;
    ctx.slice_count = s->slice && s->slice < count ? (count + s->slice - 1) / s->slice : 1;
    return Step::Done;
}
Step emit_slice(TaskCtx& ctx, uint32_t slice)
{
    const auto* s = static_cast<const StubEmit*>(ctx.settings);
    EmitState* state = static_cast<EmitState*>(static_cast<TaskState*>(ctx.task_state));
    ages::Array<ages_pcg_point>& points = state->points->points;
    const uint32_t step = ctx.slice_count > 1 ? s->slice : points.size();
    const dvec3 lo = ctx.cell->bounds.min, size = sub(ctx.cell->bounds.max, lo);
    // The scratch arena is only borrowed to exercise it.
    uint64_t* hashes = ctx.scratch->alloc<uint64_t>(step ? step : 1);
    if (!hashes) return Step::Error;
    uint32_t n = 0;
    for (uint32_t i = slice * step; i < points.size() && n < step; ++i, ++n) {
        const ages_pcg_cell_key& k = ctx.cell->key;
        hashes[n] = mix64(mix64(uint32_t(ctx.seed) ^ (uint64_t(uint32_t(k.x)) << 32)) ^
                          mix64((uint64_t(uint32_t(k.y)) << 32) | uint32_t(k.z)) ^ i);
        const uint64_t h = hashes[n];
        const dvec3 pos = add(lo, mul(size, v3(double(h & 0xFFFFF) / 1048576.0, double((h >> 20) & 0xFFFFF) / 1048576.0,
                                               double((h >> 40) & 0xFFFFF) / 1048576.0)));
        float density = 0.5f;
        for (uint32_t p = 0; p < ctx.input_count; ++p)
            for (uint32_t d = 0; d < ctx.inputs[p].count; ++d) {
                const Data* in = ctx.inputs[p].items[d];
                const ages_pcg_dbox b = in->vt->bounds(in);
                if (pos.x >= b.min.x && pos.x <= b.max.x && pos.y >= b.min.y && pos.y <= b.max.y) density += 0.125f;
            }
        points[i] = make_point(pos, density, int32_t(h >> 32));
    }
    return Step::Done;
}
Step emit_finish(TaskCtx& ctx)
{
    EmitState* state = static_cast<EmitState*>(static_cast<TaskState*>(ctx.task_state));
    StubPoints* p = state->points;
    state->points = nullptr;
    emit_state_destroy(state, *ctx.host);
    ctx.task_state = nullptr;
    return publish_points(ctx, p);
}

Step copy_finish(TaskCtx& ctx)
{
    StubPoints* p = new_points(*ctx.host);
    if (!p || !append_points(ctx, p)) {
        if (p) ctx.host->destroy(p);
        return Step::Error;
    }
    return publish_points(ctx, p);
}

Step gate_finish(TaskCtx& ctx)
{
    const uint32_t pin = input_point_count(ctx) & 1u;
    StubPoints* p = new_points(*ctx.host);
    if (!p || !append_points(ctx, p)) {
        if (p) ctx.host->destroy(p);
        return Step::Error;
    }
    ctx.out->deactivate(pin ^ 1u);
    return publish_points(ctx, p, pin);
}

Step shrink_finish(TaskCtx& ctx)
{
    if (input_point_count(ctx) <= 1) {
        ctx.out->deactivate(0);
        return Step::Done;
    }
    StubPoints* p = new_points(*ctx.host);
    if (!p || !append_points(ctx, p)) {
        if (p) ctx.host->destroy(p);
        return Step::Error;
    }
    p->points.resize(p->points.size() - 1);
    return publish_points(ctx, p);
}

Step count_finish(TaskCtx& ctx)
{
    StubPoints* p = new_points(*ctx.host);
    if (!p) return Step::Error;
    for (uint32_t i = 0; i < ctx.inputs[0].count && i < 1024; ++i)
        p->points.push(make_point(ctx.cell->bounds.min, 1.0f, int32_t(i)));
    return publish_points(ctx, p);
}

Step spawn_finish(TaskCtx& ctx)
{
    const auto* s = static_cast<const StubSpawn*>(ctx.settings);
    for (uint32_t i = 0; i < ctx.inputs[0].count; ++i) {
        const Data* d = ctx.inputs[0].items[i];
        if (d->vt != &kPointsVT) continue;
        const ages::Array<ages_pcg_point>& points = as_points(d)->points;
        const uint32_t n = points.size();
        if (!n) continue;
        auto* transforms = ctx.scratch->alloc<ages_pcg_dtransform>(n);
        auto* custom = ctx.scratch->alloc<float>(n);
        auto* seeds = ctx.scratch->alloc<int32_t>(n);
        if (!transforms || !custom || !seeds) return Step::Error;
        for (uint32_t k = 0; k < n; ++k) {
            transforms[k] = points[k].transform;
            custom[k] = points[k].density;
            seeds[k] = points[k].seed;
        }
        SpawnInstances in = {};
        in.entry_index = i;
        in.asset_id = s->asset_id + i;
        in.kind = AGES_PCG_BATCH_INSTANCES;
        in.count = n;
        in.custom_float_count = 1;
        in.transforms = transforms;
        in.custom = custom;
        in.seeds = seeds;
        in.local_bounds = ages_pcg_dbox{{-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}};
        if (!ctx.spawn->add_batch(in)) return Step::Error;
        ctx.scratch->reset();
    }
    forward_inputs(ctx, 0);
    return Step::Done;
}

// RAYS: one ray down per input point; two rounds ask again from the hits.
void ray_down(TaskCtx& ctx, uint32_t index, const dvec3& from)
{
    const ages_vec3 down = {-ctx.space->up.x, -ctx.space->up.y, -ctx.space->up.z};
    const dvec3 origin = add(from, scale(widen(ctx.space->up), 100.0));
    ctx.queries->set_ray(index, origin, down, 1000.0, 1, 0);
}
Step rays_prepare(TaskCtx& ctx)
{
    const uint32_t n = input_point_count(ctx);
    if (!n) return Step::Done;
    const uint32_t first = ctx.queries->reserve(n);
    if (first == AGES_PCG_NONE) return Step::Error;
    uint32_t at = first;
    for (uint32_t i = 0; i < ctx.inputs[0].count; ++i) {
        const Data* d = ctx.inputs[0].items[i];
        if (d->vt != &kPointsVT) continue;
        for (const ages_pcg_point& p : as_points(d)->points)
            if (at < first + n) ray_down(ctx, at++, p.transform.pos);
    }
    return Step::NeedQueries;
}
Step rays_finish(TaskCtx& ctx)
{
    const auto* s = static_cast<const StubRays*>(ctx.settings);
    const uint32_t n = input_point_count(ctx);
    if (s->rounds > 1 && n && ctx.queries->count() == n) {
        const uint32_t first = ctx.queries->reserve(n);
        if (first == AGES_PCG_NONE) return Step::Error;
        for (uint32_t i = 0; i < n; ++i) {
            const ages_pcg_query_result* r = ctx.queries->result(i);
            if (!r) return Step::Error;
            ray_down(ctx, first + i, r->position);
        }
        return Step::NeedQueries;
    }
    StubPoints* p = new_points(*ctx.host);
    if (!p) return Step::Error;
    const uint32_t first = ctx.queries->count() - n;
    for (uint32_t i = 0; i < n; ++i) {
        const ages_pcg_query_result* r = ctx.queries->result(first + i);
        const ages_pcg_query& q = ctx.queries->queries[first + i];
        // The answer must be the one to this ray.
        if (!r || r->position.x != q.origin.x || r->position.y != q.origin.y) {
            ctx.host->destroy(p);
            return Step::Error;
        }
        if (r->hit) p->points.push(make_point(r->position, 1.0f, int32_t(i)));
    }
    return publish_points(ctx, p);
}

Step fail_finish(TaskCtx& ctx)
{
    if (static_cast<const StubFail*>(ctx.settings)->fail) {
        ctx.diag->report(AGES_LOG_ERROR, AGES_PCG_DIAG_RUNTIME, AGES_PCG_NONE, "stub failure");
        return Step::Error;
    }
    forward_inputs(ctx, 0);
    return Step::Done;
}

Step branch_finish(TaskCtx& ctx)
{
    const uint32_t pin = static_cast<const ages_pcg_branch_settings*>(ctx.settings)->output_to_b ? 1u : 0u;
    ctx.out->deactivate(pin ^ 1u);
    forward_inputs(ctx, pin);
    return Step::Done;
}

bool emit_validate(const void* settings, const Strings& strings, DiagSink& diag)
{
    const auto* s = static_cast<const StubEmit*>(settings);
    const char* selector = strings.at(s->selector);
    if (selector && selector[0] == '.') {
        diag.report(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SELECTOR, AGES_PCG_NONE, "selector \"%s\" does not parse",
                    selector);
        return false;
    }
    return true;
}
float emit_influence(const void* settings, const ages_space&) { return static_cast<const StubEmit*>(settings)->margin; }

// An override pin replaces a uint32 field by the number of rows connected to it.
bool apply_override(int32_t, void* settings, uint32_t offset, const Data* param, Strings&, DiagSink&)
{
    const uint32_t value = uint32_t(param->vt->element_count(param));
    memcpy(static_cast<uint8_t*>(settings) + offset, &value, 4);
    return true;
}

const ages_pcg_get_sources_settings kSourcesDefaults = {AGES_PCG_DATA_SPATIAL, AGES_PCG_TAGS_ALL, 0, {}, 0};
const ages_pcg_get_param_settings kParamDefaults = {0, 0};
const ages_pcg_branch_settings kBranchDefaults = {0, 0};
const StubEmit kEmitDefaults = {16, 0, AGES_PCG_NONE, 0.0f};
const StubSpawn kSpawnDefaults = {1000};
const StubRays kRaysDefaults = {1};
const StubFail kFailDefaults = {1};

#define PINS(t) t, uint32_t(sizeof(t) / sizeof(t[0]))

}  // namespace

void register_stubs(NodeRegistry& nodes, DataRegistry& data)
{
    const auto add_kind = [&nodes](int32_t kind, const char* name, uint32_t flags, uint32_t size, const void* defaults,
                                   const PinSpec* pins, uint32_t pin_count, Step (*prepare)(TaskCtx&),
                                   Step (*slice)(TaskCtx&, uint32_t), Step (*finish)(TaskCtx&)) {
        NodeKind k = {};
        k.kind = kind;
        k.version = 1;
        k.flags = flags;
        k.settings_size = size;
        k.default_settings = defaults;
        k.pins = pins;
        k.pin_count = pin_count;
        k.name = name;
        k.prepare = prepare;
        k.run_slice = slice;
        k.finish = finish;
        if (kind == STUB_EMIT) {
            k.validate = emit_validate;
            k.influence = emit_influence;
        }
        nodes.add(k);
    };
    add_kind(AGES_PCG_NODE_INPUT, "Input", 0, 0, nullptr, PINS(kInputPins), nullptr, nullptr, input_finish);
    add_kind(AGES_PCG_NODE_GET_SOURCES, "GetSources", 0, sizeof kSourcesDefaults, &kSourcesDefaults, PINS(kSourcesPins),
             nullptr, nullptr, sources_finish);
    add_kind(AGES_PCG_NODE_GET_PARAM, "GetParam", 0, sizeof kParamDefaults, &kParamDefaults, PINS(kGetParamPins),
             nullptr, nullptr, param_finish);
    add_kind(AGES_PCG_NODE_BRANCH, "Branch", NODE_CONTROL_FLOW, sizeof kBranchDefaults, &kBranchDefaults,
             PINS(kBranchPins), nullptr, nullptr, branch_finish);
    add_kind(STUB_EMIT, "StubEmit", NODE_USES_SEED | NODE_SPLITTABLE, sizeof kEmitDefaults, &kEmitDefaults,
             PINS(kEmitPins), emit_prepare, emit_slice, emit_finish);
    add_kind(STUB_COPY, "StubCopy", 0, 0, nullptr, PINS(kCopyPins), nullptr, nullptr, copy_finish);
    add_kind(STUB_GATE, "StubGate", NODE_CONTROL_FLOW, 0, nullptr, PINS(kGatePins), nullptr, nullptr, gate_finish);
    add_kind(STUB_COUNT, "StubCount", NODE_CONTENT_CRC, 0, nullptr, PINS(kCopyPins), nullptr, nullptr, count_finish);
    add_kind(STUB_SPAWN, "StubSpawn", NODE_SPAWNER, sizeof kSpawnDefaults, &kSpawnDefaults, PINS(kSpawnPins), nullptr,
             nullptr, spawn_finish);
    add_kind(STUB_RAYS, "StubRays", NODE_HOST_QUERIES, sizeof kRaysDefaults, &kRaysDefaults, PINS(kCopyPins),
             rays_prepare, nullptr, rays_finish);
    add_kind(STUB_FAIL, "StubFail", 0, sizeof kFailDefaults, &kFailDefaults, PINS(kCopyPins), nullptr, nullptr,
             fail_finish);
    add_kind(STUB_SHRINK, "StubShrink", NODE_CONTROL_FLOW, 0, nullptr, PINS(kCopyPins), nullptr, nullptr, shrink_finish);
    nodes.apply_override = apply_override;

    data.heightfield = make_heightfield;
    data.volume = make_volume;
    data.points = make_source_points;
    data.params = make_params;
}

}  // namespace pcg
}  // namespace ages
