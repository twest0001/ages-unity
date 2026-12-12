// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runs one node outside the runtime: builds its TaskCtx, steps the phases and
// keeps what it published. Also text dumps and golden files for node outputs.
#ifndef AGES_PCG_TEST_HARNESS_HPP
#define AGES_PCG_TEST_HARNESS_HPP

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <functional>
#include <string>
#include <vector>

// The runtime's src/util.hpp and epic/data/math.hpp both declare small vector
// helpers in ages::pcg. Rename the runtime's while including its headers.
#include "ages/core/hash_map.hpp"
#include "src/iface/pcg_iface.hpp"
#define v3 rt_v3
#define dot rt_dot
#define cross rt_cross
#define length rt_length
#define vmin rt_vmin
#define vmax rt_vmax
#define box_union rt_box_union
#include "src/spawn.hpp"
#include "src/strings.hpp"
#undef v3
#undef dot
#undef cross
#undef length
#undef vmin
#undef vmax
#undef box_union

#include "epic/data/data.hpp"
#include "epic/data/spatial.hpp"
#include "epic/nodes/common.hpp"
#include "test_support.hpp"

namespace pcg_test {

using namespace ages::pcg;

// Axis conventions the tests run in.
inline ages_space z_up_space()  // right-handed, canonical axes = host axes
{
    ages_space s = {};
    s.size = sizeof s;
    s.version = AGES_SPACE_VERSION;
    s.right = {1, 0, 0};
    s.forward = {0, 1, 0};
    s.up = {0, 0, 1};
    s.meters_per_unit = 1;
    return s;
}
inline ages_space y_up_space()  // left-handed
{
    ages_space s = z_up_space();
    s.forward = {0, 0, 1};
    s.up = {0, 1, 0};
    return s;
}

struct Batch {
    uint32_t entry, sub, flags, floats;
    uint64_t asset;
    int32_t kind;
    std::vector<ages_pcg_dtransform> transforms;
    std::vector<float> custom;
    std::vector<int32_t> seeds;
};

struct Result {
    bool ok = false;
    std::vector<std::vector<Data*>> out;  // per OUT pin
    std::vector<Batch> batches;
    std::vector<ages_pcg_diag> diags;
    uint32_t slices = 0, queries = 0;
    const PointData* points(uint32_t pin = 0, uint32_t i = 0) const
    {
        CHECK(pin < out.size() && i < out[pin].size() && is_points(out[pin][i]));
        return as_points(out[pin][i]);
    }
};

using Inputs = std::vector<std::vector<Data*>>;

// TestHost that honours any alignment (the runtime may ask for cache lines).
struct AlignedHost : TestHost {
    AlignedHost()
    {
        api.mem_alloc = [](void* user, uint64_t size, uint64_t align, uint32_t) -> void* {
            if (align < sizeof(void*)) align = sizeof(void*);
            void* raw = malloc(size_t(size + align + sizeof(void*)));
            if (!raw) return nullptr;
            const uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
            reinterpret_cast<void**>(at)[-1] = raw;
            ++static_cast<AlignedHost*>(static_cast<TestHost*>(user))->live;
            return reinterpret_cast<void*>(at);
        };
        api.mem_free = [](void* user, void* ptr) {
            if (!ptr) return;
            --static_cast<AlignedHost*>(static_cast<TestHost*>(user))->live;
            free(static_cast<void**>(ptr)[-1]);
        };
    }
};

struct Harness {
    AlignedHost th;
    ages_space space;
    ages::Host host;
    StringTable table;
    NodeRegistry reg;
    DataRegistry sources_registry = {};
    std::string strings = std::string(1, '\0');
    std::vector<uint8_t> section;  // the graph's settings section
    CellInfo cell = {};
    std::vector<SourceRef> sources;
    std::vector<ParamValue> params;
    int32_t node_seed = 12345;
    int32_t generator_seed = 7;
    bool reverse_slices = false;
    std::function<ages_pcg_query_result(const ages_pcg_query&)> answer;
    std::vector<Data*> owned;

    explicit Harness(const ages_space& s = z_up_space())
        : space(s), host((th.space = s, &th.api)), table(host)
    {
        register_nodes(reg);
        register_data_kinds(sources_registry);
        cell.cell_box = {{-kFarAway, -kFarAway, -kFarAway}, {kFarAway, kFarAway, kFarAway}};
        set_generator(v3(0, 0, 0), v3(1000, 1000, 1000));
        cell.seed_quantum = default_seed_quantum(space);
    }
    ~Harness()
    {
        for (size_t i = owned.size(); i-- > 0;) data_release(owned[i], host);
    }

    // `half` is in host axes. Resets an unpartitioned cell.
    void set_generator(Vec3 centre, Vec3 half)
    {
        cell.generator_transform = {{0, 0, 0, 1}, centre, {1, 1, 1}};
        cell.generator_half_extents = half;
        cell.bounds = {centre - half, centre + half};
    }
    // Restricts to the grid cell (x, y) of size `size` on the right/forward plane.
    void set_cell(int32_t x, int32_t y, double size)
    {
        const Frame f = Frame::from_space(space);
        cell.key.x = x;
        cell.key.y = y;
        cell.key.z = 0;
        cell.key.grid_m = static_cast<uint32_t>(size);
        cell.cell_size = size;
        const Box slab = f.to_h(Box{{x * size, y * size, -kFarAway}, {(x + 1) * size, (y + 1) * size, kFarAway}});
        cell.cell_box = slab;
        const Vec3 c = cell.generator_transform.pos, h = cell.generator_half_extents;
        cell.bounds = box_overlap(Box{c - h, c + h}, slab);
    }

    uint32_t str(const char* s)
    {
        const uint32_t at = uint32_t(strings.size());
        strings += s;
        strings.push_back('\0');
        return at;
    }
    uint32_t id(const char* s)
    {
        table.intern(s, uint32_t(strlen(s)));
        return ages_name_id(s);
    }
    uint64_t put(const void* bytes, uint64_t size)
    {
        while (section.size() & 7u) section.push_back(0);
        const uint64_t at = section.size();
        const uint8_t* p = static_cast<const uint8_t*>(bytes);
        section.insert(section.end(), p, p + size);
        return at;
    }

    Data* keep(Data* d)
    {
        CHECK(d);
        data_retain(d);
        owned.push_back(d);
        return d;
    }

    PointData* points(const std::vector<Point>& list)
    {
        PointData* d = point_data_new(host, Frame::from_space(space));
        CHECK(d);
        for (const Point& p : list) CHECK(d->points.push(p));
        CHECK(d->elements.set_rows(d->points.size()));
        d->seed_quantum = cell.seed_quantum;
        keep(d);
        return d;
    }
    // A float attribute on a point item built by points().
    void attribute(PointData* d, const char* name, const std::vector<double>& values)
    {
        const int32_t col = d->elements.create(id(name), AGES_PCG_ATTR_F64, value_f64(0));
        CHECK(col >= 0);
        for (uint32_t i = 0; i < values.size(); ++i) CHECK(d->elements.set(col, i, value_f64(values[i]), d->frame));
    }

    SourceBuild source_build(uint64_t source_id)
    {
        SourceBuild b = {};
        b.host = &host;
        b.space = &space;
        strings_view.table = &table;
        b.strings = &strings_view;
        b.transform = {{0, 0, 0, 1}, {0, 0, 0}, {1, 1, 1}};
        b.source_id = source_id;
        return b;
    }
    // A terrain of nx * ny samples from (x0, y0) on the right/forward plane,
    // `spacing` apart, with height(right, forward).
    Data* heightfield(double x0, double y0, uint32_t nx, uint32_t ny, double spacing,
                      const std::function<double(double, double)>& height)
    {
        std::vector<float> h(size_t(nx) * ny);
        for (uint32_t j = 0; j < ny; ++j)
            for (uint32_t i = 0; i < nx; ++i) h[size_t(j) * nx + i] = float(height(x0 + i * spacing, y0 + j * spacing));
        ages_pcg_heightfield_desc d = {};
        d.size = sizeof d;
        d.version = AGES_PCG_HEIGHTFIELD_DESC_VERSION;
        d.samples_x = nx;
        d.samples_y = ny;
        d.spacing_x = d.spacing_y = spacing;
        d.height_scale = 1;
        d.heights.data = h.data();
        d.heights.count = h.size();
        d.heights.stride = sizeof(float);
        SourceBuild b = source_build(1);
        const Frame f = Frame::from_space(space);
        b.transform.pos = f.to_h(v3(x0, y0, 0));
        // The terrain's local axes are the host's right/forward/up.
        b.transform.rot = {0, 0, 0, 1};
        Data* out = nullptr;
        CHECK(sources_registry.heightfield(b, d, &out) == AGES_OK);
        return keep(out);
    }

    // A box volume of half size `half` centred on `centre` (host axes).
    Data* volume(Vec3 centre, Vec3 half, float steepness = 1.0f)
    {
        ages_pcg_volume_desc d = {};
        d.size = sizeof d;
        d.version = AGES_PCG_VOLUME_DESC_VERSION;
        d.half_extents = {half.x, half.y, half.z};
        d.steepness = steepness;
        SourceBuild b = source_build(2);
        b.transform.pos = centre;
        Data* out = nullptr;
        CHECK(sources_registry.volume(b, d, &out) == AGES_OK);
        return keep(out);
    }
    // A mesh in host axes; `colors` and `uvs` are per vertex or empty.
    Data* mesh(const std::vector<ages_vec3>& positions, const std::vector<uint32_t>& indices,
               const std::vector<Vec4>& colors = {}, const std::vector<Vec2>& uvs = {})
    {
        std::vector<float> c, u;
        for (const Vec4& v : colors) c.insert(c.end(), {float(v.x), float(v.y), float(v.z), float(v.w)});
        for (const Vec2& v : uvs) u.insert(u.end(), {float(v.x), float(v.y)});
        ages_pcg_mesh_desc d = {};
        d.size = sizeof d;
        d.version = AGES_PCG_MESH_DESC_VERSION;
        d.positions.data = positions.data();
        d.positions.count = positions.size();
        d.positions.stride = sizeof(ages_vec3);
        d.indices.data = indices.data();
        d.indices.count = indices.size();
        d.indices.stride = sizeof(uint32_t);
        if (!c.empty()) {
            d.colors.data = c.data();
            d.colors.count = colors.size();
            d.colors.stride = 4 * sizeof(float);
        }
        if (!u.empty()) {
            d.uv0.data = u.data();
            d.uv0.count = uvs.size();
            d.uv0.stride = 2 * sizeof(float);
        }
        const SourceBuild b = source_build(3);
        Data* out = nullptr;
        CHECK(sources_registry.mesh(b, d, &out) == AGES_OK);
        return keep(out);
    }
    // An attribute set with one double column.
    Data* param(const char* name, const std::vector<double>& values)
    {
        ParamData* d = param_data_new(host, Frame::from_space(space));
        CHECK(d && d->elements.set_rows(uint32_t(values.size())));
        const int32_t col = d->elements.create(id(name), AGES_PCG_ATTR_F64, value_f64(0));
        CHECK(col >= 0);
        for (uint32_t i = 0; i < values.size(); ++i) CHECK(d->elements.set(col, i, value_f64(values[i]), d->frame));
        d->last = selector_attribute(id(name));
        keep(d);
        return d;
    }
    // A typed constant in the settings section.
    ages_pcg_constant constant(double value)
    {
        ages_pcg_constant c = {};
        c.offset = put(&value, sizeof value);
        c.type = AGES_PCG_ATTR_F64;
        return c;
    }
    void tag(Data* d, const char* text) { CHECK(d->tags.add(id(text))); }

    // A spline through `at` (canonical) with smooth tangents.
    SplineData* spline(const std::vector<Vec3>& at, bool closed, int32_t interp = AGES_PCG_INTERP_CURVE)
    {
        SplineData* d = spline_data_new(host, Frame::from_space(space));
        CHECK(d);
        d->transform = xform_identity();
        d->closed = closed;
        const size_t n = at.size();
        for (size_t i = 0; i < n; ++i) {
            const Vec3 prev = closed ? at[(i + n - 1) % n] : at[i ? i - 1 : 0];
            const Vec3 next = closed ? at[(i + 1) % n] : at[i + 1 < n ? i + 1 : n - 1];
            SplinePoint p = {};
            p.position = at[i];
            p.arrive = p.leave = (next - prev) * 0.5;
            p.rotation = quat_identity();
            p.scale = v3s(1);
            p.interp = interp;
            CHECK(d->control.push(p));
        }
        CHECK(spline_build_reparam(d));
        CHECK(d->elements.set_rows(uint32_t(n)));
        d->seed_quantum = cell.seed_quantum;
        keep(d);
        return d;
    }
    // Answers rays with the plane up = `height` (canonical = z_up_space only);
    // rays starting at right > `miss_beyond` miss.
    void ground(double height, double miss_beyond = 1e300)
    {
        answer = [height, miss_beyond](const ages_pcg_query& q) {
            ages_pcg_query_result r = {};
            r.query_id = q.query_id;
            const double t = q.direction.z < 0 ? (height - q.origin.z) / q.direction.z : -1;
            if (t < 0 || t > q.max_distance || q.origin.x > miss_beyond) return r;
            r.hit = 1;
            r.position = {q.origin.x + q.direction.x * t, q.origin.y + q.direction.y * t, height};
            r.normal = {0, -0.6f, 0.8f};
            r.distance = float(t);
            r.hit_object = 77;
            return r;
        };
    }

    int32_t effective(const NodeKind& k) const
    {
        return effective_node_seed((k.flags & NODE_USES_SEED) != 0, node_seed, generator_seed);
    }

    Result run(int32_t kind, const void* node_settings, const Inputs& inputs = {})
    {
        Result r;
        const NodeKind* k = reg.find(kind);
        CHECK(k);
        std::vector<uint64_t> aligned((k->settings_size + 7) / 8 + 1, 0);
        if (k->settings_size) memcpy(aligned.data(), node_settings ? node_settings : k->default_settings, k->settings_size);

        const PinSpec* table_pins = k->pins;
        uint32_t table_count = k->pin_count;
        PinSpec dynamic[64];
        if ((k->flags & NODE_DYNAMIC_PINS) && k->pins_for) {
            table_count = k->pins_for(aligned.data(), dynamic, 64);
            table_pins = dynamic;
        }
        uint32_t n_out = 0;
        for (uint32_t i = 0; i < table_count; ++i) n_out += table_pins[i].direction == AGES_PCG_PIN_OUT ? 1 : 0;
        r.out.resize(n_out);

        Strings s;
        s.section = strings.data();
        s.section_size = strings.size();
        s.settings = section.data();
        s.settings_size = section.size();
        s.table = &table;

        DiagSink diag;
        diag.list.init(host);
        if (k->validate && !k->validate(aligned.data(), s, diag)) {
            for (const ages_pcg_diag& d : diag.list) r.diags.push_back(d);
            return r;
        }

        std::vector<InputPin> pins;
        uint32_t at_pin = 0;
        for (uint32_t i = 0; i < table_count; ++i) {
            if (table_pins[i].direction != AGES_PCG_PIN_IN) continue;
            InputPin p = {table_pins[i].label, 0, nullptr};
            if (at_pin < inputs.size()) {
                p.count = uint32_t(inputs[at_pin].size());
                p.items = inputs[at_pin].data();
            }
            pins.push_back(p);
            ++at_pin;
        }

        OutputSink out;
        out.init(host, n_out);
        QuerySink queries;
        queries.init(host);
        SpawnSink spawn;
        spawn.host = host;
        spawn.blocks.init(host);
        Scratch scratch;
        scratch.init(host);
        cell.sources = sources.data();
        cell.source_count = uint32_t(sources.size());
        cell.params = params.data();
        cell.param_count = uint32_t(params.size());

        TaskCtx ctx = {};
        ctx.host = &host;
        ctx.space = &space;
        ctx.strings = &s;
        ctx.settings = aligned.data();
        ctx.seed = effective(*k);
        ctx.inputs = pins.data();
        ctx.input_count = uint32_t(pins.size());
        ctx.out = &out;
        ctx.slice_count = 1;
        ctx.scratch = &scratch;
        ctx.queries = &queries;
        ctx.spawn = &spawn;
        ctx.diag = &diag;
        ctx.cell = &cell;

        auto answer_queries = [&] {
            for (uint32_t i = 0; i < queries.count(); ++i) {
                if (queries.answered[i]) continue;
                CHECK(answer);
                queries.answers[i] = answer(queries.queries[i]);
                queries.answered[i] = 1;
                ++r.queries;
            }
        };
        Step step = Step::Done;
        if (k->prepare) {
            step = k->prepare(ctx);
            scratch.reset();
            if (step == Step::NeedQueries) answer_queries();
        }
        if (step != Step::Error && k->run_slice) {
            r.slices = ctx.slice_count;
            bool need = false;
            for (uint32_t i = 0; i < r.slices && step != Step::Error; ++i) {
                step = k->run_slice(ctx, reverse_slices ? r.slices - 1 - i : i);
                scratch.reset();
                need = need || step == Step::NeedQueries;
            }
            if (need) answer_queries();
        }
        if (step != Step::Error && k->finish) {
            while ((step = k->finish(ctx)) == Step::NeedQueries) answer_queries();
        }
        if (step == Step::Error && ctx.task_state) {
            TaskState* state = static_cast<TaskState*>(ctx.task_state);
            state->destroy(state, host);
        }

        r.ok = step != Step::Error;
        if (!r.ok)
            for (const ages_pcg_diag& d : diag.list) fprintf(stderr, "node %d: %s\n", kind, d.message);
        for (Data* d : out.retained) data_retain(d);
        for (const Published& p : out.items) r.out[p.pin].push_back(keep(p.data));
        for (SpawnBlock* b : spawn.blocks) {
            Batch batch = {b->entry_index, b->sub_index, b->flags, b->custom_float_count, b->asset_id, b->kind, {}, {}, {}};
            batch.transforms.assign(b->transforms.begin(), b->transforms.end());
            batch.custom.assign(b->custom.begin(), b->custom.end());
            batch.seeds.assign(b->seeds.begin(), b->seeds.end());
            r.batches.push_back(batch);
            spawn_release(b);
        }
        for (const ages_pcg_diag& d : diag.list) r.diags.push_back(d);
        return r;
    }

private:
    Strings strings_view;
};

/* ---- text dumps and golden files ----------------------------------------------- */
inline std::string num(double v)
{
    char buffer[64];
    snprintf(buffer, sizeof buffer, "%.4f", fabs(v) < 0.00005 ? 0.0 : v);
    return buffer;
}
inline std::string num(Vec3 v) { return num(v.x) + "," + num(v.y) + "," + num(v.z); }
inline std::string num(const Xform& t)
{
    // q and -q are the same rotation.
    const double sign = t.rot.w < -1e-9 ? -1.0 : 1.0;
    return num(t.pos) + " r " + num(t.rot.x * sign) + "," + num(t.rot.y * sign) + "," + num(t.rot.z * sign) + "," +
           num(t.rot.w * sign) + " s " + num(t.scale);
}

inline std::string dump_value(const StringTable& table, const Value& v)
{
    switch (v.type) {
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_BOOL: return std::to_string(v.i);
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: {
        const char* text = table.find(uint32_t(v.u));
        return text ? std::string("'") + text + "'" : std::to_string(v.u);
    }
    case AGES_PCG_ATTR_ASSET: return std::to_string(v.u);
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_F64: return num(v.d[0]);
    default: {
        const uint32_t n = attr_type_size(v.type) / sizeof(double);
        std::string s;
        for (uint32_t i = 0; i < n && i < 10; ++i) s += (i ? "," : "") + num(v.d[i]);
        return s;
    }
    }
}

inline std::string dump_table(const StringTable& table, const AttrTable& t, uint32_t rows, const char* label)
{
    std::string s;
    for (uint32_t c = 0; c < t.column_count(); ++c) {
        const char* name = table.find(t.column(c).name_id);
        s += std::string(label) + " " + (name ? name : std::to_string(t.column(c).name_id)) + " type " +
             std::to_string(t.column(c).type) + ":";
        for (uint32_t i = 0; i < rows; ++i) s += " " + dump_value(table, t.get(int32_t(c), i));
        s += "\n";
    }
    return s;
}

inline std::string dump(const Harness& h, const Data* d)
{
    const PcgData* p = as_pcg(d);
    std::string s = "kind " + std::to_string(d->vt->kind) + " tags " + std::to_string(d->tags.count) + "\n";
    if (is_points(d)) {
        const PointArray& a = as_points(d)->points;
        s += "points " + std::to_string(a.size()) + "\n";
        for (uint32_t i = 0; i < a.size(); ++i) {
            const Point q = a.get(i);
            s += num(q.transform) + " d " + num(q.density) + " b " + num(q.bounds_min) + " " + num(q.bounds_max) +
                 " c " + num(q.color.x) + "," + num(q.color.y) + "," + num(q.color.z) + "," + num(q.color.w) +
                 " st " + num(q.steepness) + " seed " + std::to_string(q.seed) + "\n";
        }
        s += dump_table(h.table, p->elements, a.size(), "attr");
    } else {
        s += "rows " + std::to_string(p->elements.rows()) + "\n";
        s += dump_table(h.table, p->elements, p->elements.rows(), "attr");
    }
    for (uint32_t t = 0; t < d->tags.count; ++t) {
        const char* text = h.table.find(d->tags.ids[t]);
        s += std::string("tag ") + (text ? text : std::to_string(d->tags.ids[t])) + "\n";
    }
    s += dump_table(h.table, p->domain, 1, "data");
    if (d->vt->kind == AGES_PCG_DATA_HOST_SURFACE) {
        const HostSurfaceData* q = static_cast<const HostSurfaceData*>(d);
        s += "surface " + num(q->volume.min) + " " + num(q->volume.max) + " ray " + num(q->ray_direction) + " " +
             num(q->ray_length) + " layers " + std::to_string(q->layer_mask) + " flags " +
             std::to_string(q->query_flags) + "\n";
    }
    // A lazy composite is shown by the points it stands for.
    if (d->vt->kind == AGES_PCG_DATA_COMPOSITE && spatial_samplable(d)) {
        PointData* points = spatial_to_points(d);
        CHECK(points);
        points->refs = 1;
        s += "as " + dump(h, points);
        data_release(points, const_cast<Harness&>(h).host);
    }
    return s;
}

inline std::string dump(const Harness& h, const Result& r)
{
    std::string s = r.ok ? "" : "error\n";
    for (size_t pin = 0; pin < r.out.size(); ++pin) {
        for (const Data* d : r.out[pin]) s += "-- pin " + std::to_string(pin) + "\n" + dump(h, d);
    }
    for (const Batch& b : r.batches) {
        s += "-- batch entry " + std::to_string(b.entry) + " sub " + std::to_string(b.sub) + " asset " +
             std::to_string(b.asset) + " kind " + std::to_string(b.kind) + " flags " + std::to_string(b.flags) +
             " floats " + std::to_string(b.floats) + "\n";
        for (size_t i = 0; i < b.transforms.size(); ++i) {
            s += num(b.transforms[i]) + " seed " + std::to_string(b.seeds[i]) + " custom";
            for (uint32_t k = 0; k < b.floats; ++k) s += " " + num(b.custom[i * b.floats + k]);
            s += "\n";
        }
    }
    return s;
}

// Compares with tests/nodes/golden/<name>.txt. AGES_UPDATE_GOLDEN=1 rewrites it.
inline void golden(const char* name, const std::string& text)
{
    // Not __FILE__: builds map source paths to relative ones (native/CMakeLists.txt).
    const std::string path = std::string(AGES_TEST_DATA_DIR) + "/nodes/golden/" + name + ".txt";
    if (getenv("AGES_UPDATE_GOLDEN")) {
        FILE* f = fopen(path.c_str(), "wb");
        CHECK(f);
        CHECK(fwrite(text.data(), 1, text.size(), f) == text.size());
        fclose(f);
        return;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        fprintf(stderr, "no golden file %s (run with AGES_UPDATE_GOLDEN=1)\n", path.c_str());
        exit(1);
    }
    std::string want;
    char buffer[4096];
    for (size_t n; (n = fread(buffer, 1, sizeof buffer, f)) > 0;) want.append(buffer, n);
    fclose(f);
    if (want == text) return;
    size_t a = 0, b = 0, line = 1;
    while (a < want.size() && b < text.size()) {
        const size_t ea = want.find('\n', a), eb = text.find('\n', b);
        const std::string la = want.substr(a, ea - a), lb = text.substr(b, eb - b);
        if (la != lb) {
            fprintf(stderr, "%s line %zu differs\n  want: %s\n  got:  %s\n", name, line, la.c_str(), lb.c_str());
            exit(1);
        }
        a = ea + 1;
        b = eb + 1;
        ++line;
    }
    fprintf(stderr, "%s: output has a different length\n", name);
    exit(1);
}

}  // namespace pcg_test

#endif
