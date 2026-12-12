// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Internal contract of ages_deform (lead-owned; tracks send diffs to the lead).
// The data that crosses between the compiler (track A), the runtime and mesh
// code (track B) and the plugin glue (track C). Nothing here crosses the ABI.
// C++17, no exceptions, no std containers.
//
// All containers are ages::Array. A struct that owns arrays has init(Host) and
// reset(); it is never copied.
#pragma once

#include "ages/ages_deform.h"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"

namespace ages {
namespace deform {

// ---- count expressions ------------------------------------------------------
// Postfix bytecode. Variables are the mesh dimensions below.
enum Dimension : uint32_t {
    DIM_VERTEX = 0,
    DIM_TRIANGLE,
    DIM_BONE,
    DIM_UVCHANNEL,
    DIM_MORPH,
    DIM_COUNT
};
// Dimension names in expressions and domains, in Dimension order:
// "Vertex", "Triangle", "Bone", "UVChannel", "Morph".

struct ExprOp {
    int32_t op;    // owned by epic/src/expr.cpp (track A)
    float value;   // constant, or variable index
};
struct ExprRange {
    uint32_t first;  // into Program::expr_ops
    uint32_t count;  // 0 = singleton (evaluates to 1)
};

// ---- cooked program ---------------------------------------------------------
struct ProgramKernel {
    uint32_t group_size[3];
    uint32_t source_offset;  // into Program::text; NUL-terminated there
    uint32_t source_length;  // without the NUL
    char entry[48];
    uint32_t first_slot;     // into Program::slots
    uint32_t slot_count;
    uint32_t constant_size;  // bytes of cbuffer AgesDeformConstants, multiple of 16
};

// What the compiled shader declares: ABI binding_info, stored as is.
typedef ages_deform_binding_info ProgramSlot;

// The value bound to slot i of a dispatch.
struct ProgramBind {
    int32_t source;  // AGES_DEFORM_BIND_*
    uint32_t id;     // stream id or buffer index
};

enum ConstantKind : int32_t {
    CONST_VARIABLE = 1,  // arg = variable index; size = type size
    CONST_COUNT,         // arg = Dimension
    CONST_BUFFER_COUNT,  // arg = buffer index
    CONST_DUP_COUNT,
    CONST_TIME,
    CONST_DELTA_TIME,
    CONST_FRAME,
    CONST_WORLD,         // float3x4: three float4 rows (48 bytes)
    CONST_NUM_THREADS,   // int3: {threads, 1, 1}
    CONST_LAYOUT,        // arg 0 stride, 1 position, 2 normal, 3 tangent, 4 color
    CONST_LITERAL,       // arg = index into Program::literals (16 floats)
    CONST_INFLUENCES     // Mesh::influences
};
struct ProgramConstant {
    uint32_t offset;  // bytes into the cbuffer
    uint32_t size;    // bytes written
    int32_t kind;
    uint32_t arg;
};

struct ProgramDispatch {
    uint32_t kernel;
    int32_t graph_type;      // AGES_DEFORM_GRAPH_*
    uint32_t graph_name_id;
    ExprRange domain;        // thread count before group division
    uint32_t first_bind;     // slot_count of the kernel entries
    uint32_t first_constant;
    uint32_t constant_count;
};
// Program::dispatches is in execution order within each graph.

struct ProgramBuffer {
    uint32_t name_id;
    int32_t type;       // AGES_DEFORM_TYPE_*
    uint32_t stride;    // bytes
    uint32_t flags;     // AGES_DEFORM_BUFFER_*
    ExprRange count;
};

struct ProgramVariable {
    uint32_t name_id;
    int32_t type;
    char name[48];
    float value[16];
};

struct ProgramMask {
    uint32_t name_id;
    uint32_t buffer;  // index into Program::buffers (float per vertex, HOST_UPLOAD)
};

struct Program {
    Array<ProgramKernel> kernels;
    Array<ProgramSlot> slots;
    Array<ProgramDispatch> dispatches;
    Array<ProgramBind> binds;
    Array<ProgramConstant> constants;
    Array<ProgramBuffer> buffers;
    Array<ProgramVariable> variables;
    Array<ProgramMask> masks;
    Array<float> literals;
    Array<ExprOp> expr_ops;
    Array<char> text;
    uint32_t di_mask;

    void init(Host host);
    void reset();
};

// ---- track A: compiler ------------------------------------------------------
// Returns AGES_OK, or AGES_DEFORM_ERR_GRAPH with at least one error diagnostic.
// compile_graph calls validate_desc() first. The morph weight buffer is the one
// whose name_id is ages_name_id("morph_weights"). The planner runs dispatches in
// Program order, filtered by graph_type: SETUP, then TRIGGERED, then UPDATE.
ages_result compile_graph(Host host, const ages_deform_graph_desc& desc, Program& out,
                          Array<ages_deform_diagnostic>& diagnostics);
// Bounds, enum and index checks of every array and string range, and that linked
// and paired pins agree on type and domain (track A).
ages_result validate_desc(Host host, const ages_deform_graph_desc& desc,
                          Array<ages_deform_diagnostic>& diagnostics);
ages_result program_write(Host host, const Program& program, const ages_writer* out);
// The blob is untrusted: check every index and range before returning AGES_OK.
ages_result program_read(Host host, const void* blob, uint64_t blob_size, Program& out);

// ---- HLSL templates (generated at configure time, track C) -------------------
// NUL-terminated text of {hlsl,epic/hlsl}/<name>.hlsl, e.g. "kernel_common",
// "di_mesh"; null for an unknown name.
const char* hlsl_template(const char* name);

// ---- track B: meshes --------------------------------------------------------
#define AGES_DEFORM_STREAM_SLOTS 14u  // index by AGES_DEFORM_STREAM_*; 0 unused

struct MeshStream {
    Array<uint8_t> bytes;
    uint32_t stride;
    uint32_t count;
};
struct Mesh {
    uint64_t id;
    uint32_t counts[DIM_COUNT];
    uint32_t index_count;
    uint32_t influences;
    uint32_t morph_count;
    uint32_t duplicate_count;
    uint32_t users;  // instances that reference it
    MeshStream streams[AGES_DEFORM_STREAM_SLOTS];

    void init(Host host);
    void reset();
};
ages_result mesh_build(Host host, const ages_deform_mesh_desc& desc, Mesh& out);

// ---- track B: instances and planning ----------------------------------------
struct InstanceMask {
    uint32_t name_id;
    uint32_t data_version;
    Array<uint16_t> bones;  // saved in state
    Array<float> weights;   // rebuilt from the mesh
};
struct Instance {
    uint64_t program_id;
    uint64_t mesh_id;
    ages_deform_vertex_layout layout;
    uint32_t has_layout;
    uint32_t needs_setup;
    uint32_t reset_version;       // data_version of ZERO_INIT buffers
    ages_deform_affine mesh_to_world;
    Array<float> variables;       // 16 per program variable
    Array<float> morph_weights;   // mesh morph_count
    uint32_t morph_version;
    Array<uint32_t> triggers;     // pending graph name ids
    InstanceMask* masks;          // program mask count; host allocated
    uint32_t mask_count;
};

struct ProgramEntry {
    uint64_t id;
    uint32_t users;
    Program program;
};

struct World {
    Host host;
    Array<ProgramEntry*> programs;  // sorted by id
    Array<Mesh*> meshes;            // sorted by id
    HandlePool instance_ids;
    Array<Instance*> instances;     // by HandlePool::index
    uint32_t last_dispatch_count;
};

ProgramEntry* find_program(World& world, uint64_t id);  // track B
Mesh* find_mesh(World& world, uint64_t id);             // track B
Instance* find_instance(World& world, uint64_t id);     // track B

// The runtime half of the function table. Track B implements these with the same
// arguments and rules as the public calls; track C's table forwards to them.
ages_result rt_program_register(World&, uint64_t id, const void* blob, uint64_t size);
ages_result rt_program_unregister(World&, uint64_t id);
ages_result rt_mesh_register(World&, uint64_t id, const ages_deform_mesh_desc* desc);
ages_result rt_mesh_unregister(World&, uint64_t id);
ages_result rt_instance_create(World&, uint64_t program_id, uint64_t mesh_id, ages_deform_instance* out);
ages_result rt_instance_destroy(World&, ages_deform_instance);
ages_result rt_instance_set_variables(World&, ages_deform_instance, const uint32_t* ids, const float* values, uint32_t count);
ages_result rt_instance_set_morph_weights(World&, ages_deform_instance, const float* weights, uint32_t count);
ages_result rt_instance_set_mask(World&, ages_deform_instance, uint32_t name_id, const uint16_t* bones, uint32_t count);
ages_result rt_instance_get_buffers(World&, ages_deform_instance, ages_deform_buffer_desc* out, uint32_t cap, uint32_t* out_count);
ages_result rt_instance_get_buffer_data(World&, ages_deform_instance, uint32_t index, ages_deform_stream* out);
ages_result rt_frame_plan(World&, const ages_deform_frame& frame, const ages_deform_instance* instances, uint32_t count,
                          ages_deform_dispatch* out_d, uint32_t cap_d, ages_deform_binding* out_b, uint32_t cap_b,
                          uint8_t* out_c, uint32_t cap_c, ages_deform_plan_counts* out_counts);
ages_result rt_skin_matrices(const ages_deform_skin_job& job, uint32_t begin, uint32_t end);
ages_result rt_skin_reference(const ages_deform_reference_job& job, uint32_t begin, uint32_t end);

void world_init(World& world, Host host);
void world_destroy(World& world);  // frees every instance, mesh and program
// A record with default values and empty masks for a known program and mesh;
// null when out of memory. Counts the users of both.
Instance* instance_allocate(World& world, ProgramEntry& program, Mesh& mesh);
ages_result rt_instance_set_output_layout(World&, ages_deform_instance, const ages_deform_vertex_layout* layout);
ages_result rt_instance_set_transform(World&, ages_deform_instance, const ages_deform_affine* mesh_to_world);
ages_result rt_instance_trigger(World&, ages_deform_instance, uint32_t name_id);
ages_result rt_instance_reset(World&, ages_deform_instance);

// ---- track C: state ---------------------------------------------------------
ages_result world_save(const World& world, const ages_writer* out);
ages_result world_load(World& world, const void* blob, uint64_t size);

}  // namespace deform
}  // namespace ages
