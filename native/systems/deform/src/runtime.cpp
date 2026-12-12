// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Programs, meshes and instances, buffer sizing and the frame planner. Each
// frame an instance runs its setup dispatches (if needed), then its pending
// triggered graphs, then its update dispatches, each group in program order.

#include <string.h>

#include "ages/epic/ages_deform_epic.h"

namespace ages {
namespace deform {
namespace {

constexpr uint32_t kMaxElements = 1u << 26;
constexpr uint32_t kMaxGroupsPerAxis = 65535u;

// The compiler names the one morph weight buffer "morph_weights" (FNV-1a).
uint32_t morph_name_id()
{
    uint32_t h = 2166136261u;
    for (const char* c = "morph_weights"; *c; ++c) {
        h ^= static_cast<uint8_t>(*c);
        h *= 16777619u;
    }
    return h;
}

template <class T>
uint32_t lower_bound(const Array<T*>& list, uint64_t id)
{
    uint32_t lo = 0, hi = list.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (list[mid]->id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

template <class T>
T* find_by_id(Array<T*>& list, uint64_t id)
{
    const uint32_t at = lower_bound(list, id);
    return at < list.size() && list[at]->id == id ? list[at] : nullptr;
}

uint32_t evaluate(const Program& program, ExprRange range, const Mesh& mesh)
{
    if (!range.count) return 1;
    float values[DIM_COUNT];
    for (uint32_t i = 0; i < DIM_COUNT; ++i) values[i] = static_cast<float>(mesh.counts[i]);
    const float v = epic::expr_eval(program.expr_ops.data() + range.first, range.count, values, DIM_COUNT);
    if (!(v > 0.0f)) return 0;
    return v >= static_cast<float>(kMaxElements) ? kMaxElements : static_cast<uint32_t>(v);
}

uint32_t buffer_elements(const Program& program, uint32_t buffer, const Mesh& mesh)
{
    const uint32_t n = evaluate(program, program.buffers[buffer].count, mesh);
    return n ? n : 1;
}

bool mesh_fits(const Program& program, const Mesh& mesh)
{
    auto uses = [&](int32_t di) { return (program.di_mask & (1u << di)) != 0; };
    const bool skinned = mesh.influences && mesh.counts[DIM_BONE];
    if ((uses(AGES_DEFORM_DI_SKIN) || uses(AGES_DEFORM_DI_MASK)) && !skinned) return false;
    if (uses(AGES_DEFORM_DI_MORPH) && !mesh.morph_count) return false;
    if ((uses(AGES_DEFORM_DI_CONNECTIVITY) || uses(AGES_DEFORM_DI_HALFEDGE)) && !mesh.index_count) return false;
    return true;
}

// Instances survive a program replacement only if their saved data still fits.
bool same_interface(const Program& a, const Program& b)
{
    if (a.variables.size() != b.variables.size() || a.masks.size() != b.masks.size()) return false;
    for (uint32_t i = 0; i < a.variables.size(); ++i)
        if (a.variables[i].name_id != b.variables[i].name_id || a.variables[i].type != b.variables[i].type) return false;
    for (uint32_t i = 0; i < a.masks.size(); ++i)
        if (a.masks[i].name_id != b.masks[i].name_id) return false;
    return true;
}

void instance_free(World& world, Instance* in)
{
    if (!in) return;
    if (ProgramEntry* p = find_program(world, in->program_id)) --p->users;
    if (Mesh* m = find_mesh(world, in->mesh_id)) --m->users;
    for (uint32_t i = 0; i < in->mask_count; ++i) {
        in->masks[i].bones.reset();
        in->masks[i].weights.reset();
    }
    world.host.free(in->masks);
    in->variables.reset();
    in->morph_weights.reset();
    in->triggers.reset();
    world.host.destroy(in);
}

void program_free(World& world, ProgramEntry* entry)
{
    entry->program.reset();
    world.host.destroy(entry);
}

void mesh_free(World& world, Mesh* mesh)
{
    mesh->reset();
    world.host.destroy(mesh);
}

}  // namespace

void world_init(World& world, Host host)
{
    world.host = host;
    world.programs.init(host);
    world.meshes.init(host);
    world.instance_ids.init(host, AGES_DEFORM_MAX_INSTANCES);
    world.instances.init(host);
    world.last_dispatch_count = 0;
}

void world_destroy(World& world)
{
    for (Instance* in : world.instances) instance_free(world, in);
    world.instances.reset();
    for (ProgramEntry* p : world.programs) program_free(world, p);
    world.programs.reset();
    for (Mesh* m : world.meshes) mesh_free(world, m);
    world.meshes.reset();
}

ProgramEntry* find_program(World& world, uint64_t id) { return find_by_id(world.programs, id); }
Mesh* find_mesh(World& world, uint64_t id) { return find_by_id(world.meshes, id); }
Instance* find_instance(World& world, uint64_t id)
{
    if (!world.instance_ids.valid(id)) return nullptr;
    const uint32_t index = HandlePool::index(id);
    return index < world.instances.size() ? world.instances[index] : nullptr;
}

// ---- programs and meshes ------------------------------------------------------
ages_result rt_program_register(World& world, uint64_t id, const void* blob, uint64_t size)
{
    ProgramEntry* entry = world.host.create<ProgramEntry>();
    if (!entry) return AGES_ERR_OUT_OF_MEMORY;
    entry->id = id;
    entry->users = 0;
    const ages_result read = program_read(world.host, blob, size, entry->program);
    if (read != AGES_OK) {
        program_free(world, entry);
        return read;
    }
    const uint32_t at = lower_bound(world.programs, id);
    if (at < world.programs.size() && world.programs[at]->id == id) {
        ProgramEntry* old = world.programs[at];
        if (old->users) {
            bool fits = same_interface(old->program, entry->program);
            for (Instance* in : world.instances)
                if (fits && in && in->program_id == id) fits = mesh_fits(entry->program, *find_mesh(world, in->mesh_id));
            if (!fits) {
                program_free(world, entry);
                return AGES_ERR_STATE;
            }
        }
        entry->users = old->users;
        world.programs[at] = entry;
        program_free(world, old);
        for (Instance* in : world.instances)
            if (in && in->program_id == id) in->needs_setup = 1;
        return AGES_OK;
    }
    if (!world.programs.insert(at, entry)) {
        program_free(world, entry);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result rt_program_unregister(World& world, uint64_t id)
{
    const uint32_t at = lower_bound(world.programs, id);
    if (at >= world.programs.size() || world.programs[at]->id != id) return AGES_ERR_NOT_FOUND;
    if (world.programs[at]->users) return AGES_ERR_STATE;
    program_free(world, world.programs[at]);
    world.programs.remove_at(at);
    return AGES_OK;
}

ages_result rt_mesh_register(World& world, uint64_t id, const ages_deform_mesh_desc* desc)
{
    const uint32_t at = lower_bound(world.meshes, id);
    if (at < world.meshes.size() && world.meshes[at]->id == id) return AGES_ERR_STATE;
    Mesh* mesh = world.host.create<Mesh>();
    if (!mesh) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result built = mesh_build(world.host, *desc, *mesh);
    mesh->id = id;
    if (built != AGES_OK || !world.meshes.insert(at, mesh)) {
        mesh_free(world, mesh);
        return built != AGES_OK ? built : AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result rt_mesh_unregister(World& world, uint64_t id)
{
    const uint32_t at = lower_bound(world.meshes, id);
    if (at >= world.meshes.size() || world.meshes[at]->id != id) return AGES_ERR_NOT_FOUND;
    if (world.meshes[at]->users) return AGES_ERR_STATE;
    mesh_free(world, world.meshes[at]);
    world.meshes.remove_at(at);
    return AGES_OK;
}

// ---- instances ----------------------------------------------------------------
Instance* instance_allocate(World& world, ProgramEntry& program, Mesh& mesh)
{
    Instance* in = world.host.create<Instance>();
    if (!in) return nullptr;
    in->program_id = program.id;
    in->mesh_id = mesh.id;
    memset(&in->layout, 0, sizeof in->layout);
    in->has_layout = 0;
    in->needs_setup = 1;
    in->reset_version = 1;
    memset(&in->mesh_to_world, 0, sizeof in->mesh_to_world);
    in->mesh_to_world.m[0] = in->mesh_to_world.m[5] = in->mesh_to_world.m[10] = 1.0f;
    in->variables.init(world.host);
    in->morph_weights.init(world.host);
    in->triggers.init(world.host);
    in->morph_version = 1;
    in->masks = nullptr;
    in->mask_count = 0;
    ++program.users;
    ++mesh.users;

    const Program& p = program.program;
    bool ok = in->variables.resize(p.variables.size() * 16u) && in->morph_weights.resize(mesh.morph_count);
    for (uint32_t i = 0; ok && i < p.variables.size(); ++i)
        memcpy(&in->variables[i * 16u], p.variables[i].value, sizeof p.variables[i].value);
    if (ok && p.masks.size()) {
        in->masks = world.host.alloc<InstanceMask>(p.masks.size(), AGES_MEM_STATE);
        ok = in->masks != nullptr;
        if (ok) {
            memset(static_cast<void*>(in->masks), 0, sizeof(InstanceMask) * p.masks.size());
            in->mask_count = p.masks.size();
        }
        for (uint32_t i = 0; ok && i < in->mask_count; ++i) {
            InstanceMask& m = in->masks[i];
            m.name_id = p.masks[i].name_id;
            m.data_version = 1;
            m.bones.init(world.host);
            m.weights.init(world.host);
            ok = m.weights.resize(mesh.counts[DIM_VERTEX]);
        }
    }
    if (!ok) {
        instance_free(world, in);
        return nullptr;
    }
    return in;
}

ages_result rt_instance_create(World& world, uint64_t program_id, uint64_t mesh_id, ages_deform_instance* out)
{
    out->id = AGES_NULL_ID;
    ProgramEntry* program = find_program(world, program_id);
    Mesh* mesh = find_mesh(world, mesh_id);
    if (!program || !mesh) return AGES_ERR_NOT_FOUND;
    if (!mesh_fits(program->program, *mesh)) return AGES_DEFORM_ERR_MESH_MISMATCH;
    const uint64_t id = world.instance_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Instance* in = nullptr;
    if (index < world.instances.size() || world.instances.resize(index + 1))
        in = instance_allocate(world, *program, *mesh);
    if (!in) {
        world.instance_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    world.instances[index] = in;
    out->id = id;
    return AGES_OK;
}

ages_result rt_instance_destroy(World& world, ages_deform_instance handle)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    world.instances[HandlePool::index(handle.id)] = nullptr;
    world.instance_ids.free(handle.id);
    instance_free(world, in);
    return AGES_OK;
}

ages_result rt_instance_set_output_layout(World& world, ages_deform_instance handle,
                                          const ages_deform_vertex_layout* layout)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    const uint32_t stride = layout->stride;
    auto fits = [&](uint32_t offset, uint32_t size, bool optional) {
        if (offset == AGES_DEFORM_NO_ATTRIBUTE) return optional;
        return offset % 4 == 0 && offset <= stride && size <= stride - offset;
    };
    if (!stride || stride % 4 || stride > 2048 || !fits(layout->position_offset, 12, false) ||
        !fits(layout->normal_offset, 12, true) || !fits(layout->tangent_offset, 16, true) ||
        !fits(layout->color_offset, 4, true))
        return AGES_ERR_INVALID_ARG;
    in->layout = *layout;
    in->has_layout = 1;
    return AGES_OK;
}

ages_result rt_instance_set_variables(World& world, ages_deform_instance handle, const uint32_t* ids,
                                      const float* values, uint32_t count)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    const Program& p = find_program(world, in->program_id)->program;
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        bool found = false;
        for (uint32_t v = 0; v < p.variables.size(); ++v) {
            if (p.variables[v].name_id != ids[i]) continue;
            memcpy(&in->variables[v * 16u], values + size_t(i) * 16, 16 * sizeof(float));
            found = true;
        }
        if (!found) result = AGES_ERR_NOT_FOUND;
    }
    return result;
}

ages_result rt_instance_set_morph_weights(World& world, ages_deform_instance handle, const float* weights,
                                          uint32_t count)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    if (count != in->morph_weights.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!(weights[i] - weights[i] == 0.0f)) return AGES_ERR_INVALID_ARG;
    if (count && memcmp(in->morph_weights.data(), weights, count * sizeof(float)) != 0) {
        memcpy(in->morph_weights.data(), weights, count * sizeof(float));
        ++in->morph_version;
    }
    return AGES_OK;
}

ages_result rt_instance_set_mask(World& world, ages_deform_instance handle, uint32_t name_id, const uint16_t* bones,
                                 uint32_t count)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    const Mesh& mesh = *find_mesh(world, in->mesh_id);
    if (count > AGES_DEFORM_MAX_BONES) return AGES_ERR_INVALID_ARG;
    uint8_t in_set[AGES_DEFORM_MAX_BONES] = {};
    for (uint32_t i = 0; i < count; ++i) {
        if (bones[i] >= mesh.counts[DIM_BONE]) return AGES_ERR_INVALID_ARG;
        in_set[bones[i]] = 1;
    }
    struct Influence {
        uint32_t bone;
        float weight;
    };
    const Influence* influences =
        reinterpret_cast<const Influence*>(mesh.streams[AGES_DEFORM_STREAM_INFLUENCES].bytes.data());
    ages_result result = AGES_ERR_NOT_FOUND;
    for (uint32_t m = 0; m < in->mask_count; ++m) {
        InstanceMask& mask = in->masks[m];
        if (mask.name_id != name_id) continue;
        mask.bones.clear();
        if (!mask.bones.append(bones, count)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t v = 0; v < mask.weights.size(); ++v) {
            float sum = 0.0f;
            for (uint32_t k = 0; k < mesh.influences; ++k) {
                const Influence& x = influences[v * mesh.influences + k];
                if (in_set[x.bone]) sum += x.weight;
            }
            mask.weights[v] = sum > 1.0f ? 1.0f : sum;
        }
        ++mask.data_version;
        result = AGES_OK;
    }
    return result;
}

ages_result rt_instance_set_transform(World& world, ages_deform_instance handle,
                                      const ages_deform_affine* mesh_to_world)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    in->mesh_to_world = *mesh_to_world;
    return AGES_OK;
}

ages_result rt_instance_trigger(World& world, ages_deform_instance handle, uint32_t name_id)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    for (uint32_t pending : in->triggers)
        if (pending == name_id) return AGES_OK;
    for (const ProgramDispatch& d : find_program(world, in->program_id)->program.dispatches)
        if (d.graph_type == AGES_DEFORM_GRAPH_TRIGGERED && d.graph_name_id == name_id)
            return in->triggers.push(name_id) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    return AGES_ERR_NOT_FOUND;
}

ages_result rt_instance_reset(World& world, ages_deform_instance handle)
{
    Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    in->needs_setup = 1;
    ++in->reset_version;
    return AGES_OK;
}

ages_result rt_instance_get_buffers(World& world, ages_deform_instance handle, ages_deform_buffer_desc* out,
                                    uint32_t cap, uint32_t* out_count)
{
    const Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    const Program& p = find_program(world, in->program_id)->program;
    const Mesh& mesh = *find_mesh(world, in->mesh_id);
    const uint32_t morph_name = morph_name_id();
    for (uint32_t i = 0; i < p.buffers.size() && i < cap; ++i) {
        const ProgramBuffer& b = p.buffers[i];
        uint32_t version = (b.flags & AGES_DEFORM_BUFFER_ZERO_INIT) ? in->reset_version : 0;
        if (b.flags & AGES_DEFORM_BUFFER_HOST_UPLOAD) {
            if (b.name_id == morph_name) version = in->morph_version;
            for (uint32_t m = 0; m < p.masks.size() && m < in->mask_count; ++m)
                if (p.masks[m].buffer == i) version = in->masks[m].data_version;
        }
        out[i] = ages_deform_buffer_desc{i, b.stride, buffer_elements(p, i, mesh), b.flags, b.name_id, version};
    }
    *out_count = p.buffers.size();
    return AGES_OK;
}

ages_result rt_instance_get_buffer_data(World& world, ages_deform_instance handle, uint32_t index,
                                        ages_deform_stream* out)
{
    const Instance* in = find_instance(world, handle.id);
    if (!in) return AGES_ERR_NOT_FOUND;
    const Program& p = find_program(world, in->program_id)->program;
    if (index >= p.buffers.size() || !(p.buffers[index].flags & AGES_DEFORM_BUFFER_HOST_UPLOAD))
        return AGES_ERR_NOT_FOUND;
    for (uint32_t m = 0; m < p.masks.size() && m < in->mask_count; ++m) {
        if (p.masks[m].buffer != index) continue;
        *out = ages_deform_stream{in->masks[m].weights.data(), 4, in->masks[m].weights.size()};
        return AGES_OK;
    }
    if (p.buffers[index].name_id != morph_name_id()) return AGES_ERR_NOT_FOUND;
    *out = ages_deform_stream{in->morph_weights.data(), 4, in->morph_weights.size()};
    return AGES_OK;
}

// ---- planner ------------------------------------------------------------------
namespace {

struct Planner {
    const ages_deform_frame& frame;
    ages_deform_dispatch* out_d;  // null while sizing
    ages_deform_binding* out_b;
    uint8_t* out_c;
    ages_deform_plan_counts counts;

    void write_constants(uint8_t* to, const Program& p, const ProgramDispatch& d, const Instance& in,
                         const Mesh& mesh, uint32_t threads)
    {
        for (uint32_t i = 0; i < d.constant_count; ++i) {
            const ProgramConstant& c = p.constants[d.first_constant + i];
            uint32_t u = 0;
            const void* from = &u;
            float f = 0.0f;
            int32_t int3[3] = {static_cast<int32_t>(threads), 1, 1};
            switch (c.kind) {
                case CONST_VARIABLE: from = &in.variables[c.arg * 16u]; break;
                case CONST_LITERAL: from = &p.literals[c.arg * 16u]; break;
                case CONST_COUNT: u = mesh.counts[c.arg]; break;
                case CONST_BUFFER_COUNT: u = buffer_elements(p, c.arg, mesh); break;
                case CONST_DUP_COUNT: u = mesh.duplicate_count; break;
                case CONST_TIME: f = frame.time; from = &f; break;
                case CONST_DELTA_TIME: f = frame.delta_time; from = &f; break;
                case CONST_FRAME: u = frame.frame_number; break;
                case CONST_WORLD: from = in.mesh_to_world.m; break;
                case CONST_NUM_THREADS: from = int3; break;
                case CONST_INFLUENCES: u = mesh.influences; break;
                case CONST_LAYOUT: {
                    const uint32_t layout[5] = {in.layout.stride, in.layout.position_offset, in.layout.normal_offset,
                                                in.layout.tangent_offset, in.layout.color_offset};
                    u = layout[c.arg];
                    break;
                }
                default: break;
            }
            memcpy(to + c.offset, from, c.size);
        }
    }

    void add(ages_deform_instance handle, const Instance& in, const Program& p, const Mesh& mesh,
             const ProgramDispatch& d)
    {
        const uint32_t threads = evaluate(p, d.domain, mesh);
        if (!threads) return;
        const ProgramKernel& k = p.kernels[d.kernel];
        const uint32_t aligned =
            (k.constant_size + AGES_DEFORM_CONSTANT_ALIGN - 1) & ~(AGES_DEFORM_CONSTANT_ALIGN - 1);
        if (out_d) {
            // Matches the Index computation of the generated entry point.
            const uint32_t groups = (threads + k.group_size[0] - 1) / k.group_size[0];
            ages_deform_dispatch& out = out_d[counts.dispatch_count];
            memset(&out, 0, sizeof out);
            out.instance = handle;
            out.kernel_index = d.kernel;
            out.groups[0] = groups < kMaxGroupsPerAxis ? groups : kMaxGroupsPerAxis;
            out.groups[1] = (groups + kMaxGroupsPerAxis - 1) / kMaxGroupsPerAxis;
            out.groups[2] = 1;
            out.first_binding = counts.binding_count;
            out.binding_count = k.slot_count;
            out.constants_offset = counts.constant_bytes;
            out.constants_size = k.constant_size;
            for (uint32_t i = 0; i < k.slot_count; ++i) {
                const ProgramBind& bind = p.binds[d.first_bind + i];
                out_b[counts.binding_count + i] = ages_deform_binding{i, bind.source, bind.id, 0};
            }
            memset(out_c + counts.constant_bytes, 0, aligned);
            write_constants(out_c + counts.constant_bytes, p, d, in, mesh, threads);
        }
        ++counts.dispatch_count;
        counts.binding_count += k.slot_count;
        counts.constant_bytes += aligned;
    }

    void instance(ages_deform_instance handle, const Instance& in, const Program& p, const Mesh& mesh)
    {
        const int32_t phases[3] = {AGES_DEFORM_GRAPH_SETUP, AGES_DEFORM_GRAPH_TRIGGERED, AGES_DEFORM_GRAPH_UPDATE};
        for (int32_t phase : phases) {
            if (phase == AGES_DEFORM_GRAPH_SETUP && !in.needs_setup) continue;
            for (const ProgramDispatch& d : p.dispatches) {
                if (d.graph_type != phase) continue;
                bool wanted = phase != AGES_DEFORM_GRAPH_TRIGGERED;
                for (uint32_t name : in.triggers) wanted = wanted || name == d.graph_name_id;
                if (wanted) add(handle, in, p, mesh, d);
            }
        }
    }
};

}  // namespace

ages_result rt_frame_plan(World& world, const ages_deform_frame& frame, const ages_deform_instance* instances,
                          uint32_t count, ages_deform_dispatch* out_d, uint32_t cap_d, ages_deform_binding* out_b,
                          uint32_t cap_b, uint8_t* out_c, uint32_t cap_c, ages_deform_plan_counts* out_counts)
{
    memset(out_counts, 0, sizeof *out_counts);
    if (count > AGES_DEFORM_MAX_INSTANCES) return AGES_ERR_INVALID_ARG;
    // Size first, so that a short buffer or a bad instance changes nothing.
    Planner sizing{frame, nullptr, nullptr, nullptr, {}};
    for (uint32_t i = 0; i < count; ++i) {
        const Instance* in = find_instance(world, instances[i].id);
        if (!in) return AGES_ERR_NOT_FOUND;
        if (!in->has_layout) return AGES_DEFORM_ERR_NO_LAYOUT;
        sizing.instance(instances[i], *in, find_program(world, in->program_id)->program,
                        *find_mesh(world, in->mesh_id));
    }
    *out_counts = sizing.counts;
    if (sizing.counts.dispatch_count > cap_d || sizing.counts.binding_count > cap_b ||
        sizing.counts.constant_bytes > cap_c)
        return AGES_ERR_BUFFER_TOO_SMALL;

    Planner writing{frame, out_d, out_b, out_c, {}};
    for (uint32_t i = 0; i < count && sizing.counts.dispatch_count; ++i) {
        const Instance* in = find_instance(world, instances[i].id);
        writing.instance(instances[i], *in, find_program(world, in->program_id)->program,
                         *find_mesh(world, in->mesh_id));
    }
    for (uint32_t i = 0; i < count; ++i) {
        Instance* in = find_instance(world, instances[i].id);
        in->needs_setup = 0;
        in->triggers.clear();
    }
    world.last_dispatch_count = sizing.counts.dispatch_count;
    return AGES_OK;
}

}  // namespace deform
}  // namespace ages
