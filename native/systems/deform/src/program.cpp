// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The cooked program blob: one chunk per array of Program ({uint32 count,
// elements}), plus a HEAD chunk. The blob is untrusted: program_read checks
// every index and range the runtime will follow.

#include <string.h>

#include "ages/epic/ages_deform_compile.h"

namespace ages {
namespace deform {

void Program::init(Host host)
{
    kernels.init(host, AGES_MEM_STATE);
    slots.init(host, AGES_MEM_STATE);
    dispatches.init(host, AGES_MEM_STATE);
    binds.init(host, AGES_MEM_STATE);
    constants.init(host, AGES_MEM_STATE);
    buffers.init(host, AGES_MEM_STATE);
    variables.init(host, AGES_MEM_STATE);
    masks.init(host, AGES_MEM_STATE);
    literals.init(host, AGES_MEM_STATE);
    expr_ops.init(host, AGES_MEM_STATE);
    text.init(host, AGES_MEM_STATE);
    di_mask = 0;
}

void Program::reset()
{
    kernels.reset();
    slots.reset();
    dispatches.reset();
    binds.reset();
    constants.reset();
    buffers.reset();
    variables.reset();
    masks.reset();
    literals.reset();
    expr_ops.reset();
    text.reset();
    di_mask = 0;
}

namespace {

// Elements are written as raw bytes: none of them may have padding.
static_assert(sizeof(ProgramKernel) == 80, "no padding");
static_assert(sizeof(ProgramSlot) == 80, "no padding");
static_assert(sizeof(ProgramBind) == 8, "no padding");
static_assert(sizeof(ProgramConstant) == 16, "no padding");
static_assert(sizeof(ProgramDispatch) == 32, "no padding");
static_assert(sizeof(ProgramBuffer) == 24, "no padding");
static_assert(sizeof(ProgramVariable) == 120, "no padding");
static_assert(sizeof(ProgramMask) == 8, "no padding");
static_assert(sizeof(ExprOp) == 8, "no padding");

constexpr uint32_t kHead = AGES_FOURCC('H', 'E', 'A', 'D');
constexpr uint32_t kKern = AGES_FOURCC('K', 'E', 'R', 'N');
constexpr uint32_t kSlot = AGES_FOURCC('S', 'L', 'O', 'T');
constexpr uint32_t kDisp = AGES_FOURCC('D', 'I', 'S', 'P');
constexpr uint32_t kBind = AGES_FOURCC('B', 'I', 'N', 'D');
constexpr uint32_t kCons = AGES_FOURCC('C', 'O', 'N', 'S');
constexpr uint32_t kBuff = AGES_FOURCC('B', 'U', 'F', 'F');
constexpr uint32_t kVars = AGES_FOURCC('V', 'A', 'R', 'S');
constexpr uint32_t kMask = AGES_FOURCC('M', 'A', 'S', 'K');
constexpr uint32_t kLits = AGES_FOURCC('L', 'I', 'T', 'S');
constexpr uint32_t kExpr = AGES_FOURCC('E', 'X', 'P', 'R');
constexpr uint32_t kText = AGES_FOURCC('T', 'E', 'X', 'T');
constexpr uint32_t kAllChunks = (1u << 12) - 1;
constexpr uint32_t kMaxElements = 1u << 20;

template <class T>
void write_array(BlobWriter& w, uint32_t tag, const Array<T>& a)
{
    w.begin_chunk(tag, 1, AGES_CHUNK_REQUIRED);
    const uint32_t count = a.size();
    w.put(count);
    if (count) w.write(a.data(), uint64_t(count) * sizeof(T));
    w.end_chunk();
}

template <class T>
ages_result read_into(BlobReader& r, Array<T>& a)
{
    uint32_t count = 0;
    const ages_result head = r.get(&count);
    if (head != AGES_OK) return head;
    if (count > kMaxElements) return AGES_ERR_CORRUPT_DATA;
    return r.read_array(&a, count);
}

bool range_ok(uint32_t first, uint32_t count, uint32_t size) { return first <= size && count <= size - first; }

bool terminated(const char* s, uint32_t size) { return memchr(s, 0, size) != nullptr; }

bool constant_ok(const Program& p, const ProgramConstant& c, uint32_t cbuffer_size)
{
    if (c.offset % 4 || !range_ok(c.offset, c.size, cbuffer_size)) return false;
    switch (c.kind) {
        case CONST_VARIABLE:
            return c.size && c.size <= 64 && c.size % 4 == 0 && c.arg < p.variables.size();
        case CONST_LITERAL:
            return c.size && c.size <= 64 && c.size % 4 == 0 && c.arg < p.literals.size() / 16u;
        case CONST_COUNT: return c.size == 4 && c.arg < DIM_COUNT;
        case CONST_BUFFER_COUNT: return c.size == 4 && c.arg < p.buffers.size();
        case CONST_LAYOUT: return c.size == 4 && c.arg <= 4;
        case CONST_DUP_COUNT:
        case CONST_TIME:
        case CONST_DELTA_TIME:
        case CONST_FRAME:
        case CONST_INFLUENCES: return c.size == 4;
        case CONST_WORLD: return c.size == 48;
        case CONST_NUM_THREADS: return c.size == 12;
        default: return false;
    }
}

bool program_is_sound(const Program& p)
{
    if (p.variables.size() > AGES_DEFORM_MAX_VARIABLES) return false;
    for (const ProgramKernel& k : p.kernels) {
        if (k.group_size[0] < 1 || k.group_size[0] > 1024 || k.group_size[1] != 1 || k.group_size[2] != 1) return false;
        if (k.source_offset >= p.text.size() || k.source_length >= p.text.size() - k.source_offset) return false;
        if (p.text[k.source_offset + k.source_length] != '\0') return false;
        if (!terminated(k.entry, sizeof k.entry)) return false;
        if (k.slot_count > AGES_DEFORM_MAX_BINDINGS || !range_ok(k.first_slot, k.slot_count, p.slots.size()))
            return false;
        if (k.constant_size > AGES_DEFORM_MAX_CONSTANT_BYTES || k.constant_size % 16) return false;
    }
    for (const ProgramSlot& s : p.slots) {
        if (!terminated(s.name, sizeof s.name)) return false;
        if (s.source < AGES_DEFORM_BIND_MESH_STREAM || s.source > AGES_DEFORM_BIND_OUTPUT_VERTICES) return false;
        if (s.stream < 0 || s.stream > AGES_DEFORM_STREAM_MORPH_DELTAS) return false;
    }
    for (const ProgramBuffer& b : p.buffers) {
        if (!epic::type_is_valid(b.type) || b.stride != epic::type_size(b.type) || b.flags > 15u) return false;
        if (!range_ok(b.count.first, b.count.count, p.expr_ops.size())) return false;
    }
    for (const ProgramVariable& v : p.variables)
        if (!epic::type_is_valid(v.type) || !terminated(v.name, sizeof v.name)) return false;
    for (const ProgramMask& m : p.masks)
        if (m.buffer >= p.buffers.size() || !(p.buffers[m.buffer].flags & AGES_DEFORM_BUFFER_HOST_UPLOAD)) return false;
    for (const ProgramDispatch& d : p.dispatches) {
        if (d.kernel >= p.kernels.size()) return false;
        if (d.graph_type < AGES_DEFORM_GRAPH_SETUP || d.graph_type > AGES_DEFORM_GRAPH_TRIGGERED) return false;
        if (!range_ok(d.domain.first, d.domain.count, p.expr_ops.size())) return false;
        const ProgramKernel& k = p.kernels[d.kernel];
        if (!range_ok(d.first_bind, k.slot_count, p.binds.size())) return false;
        for (uint32_t i = 0; i < k.slot_count; ++i) {
            const ProgramBind& bind = p.binds[d.first_bind + i];
            if (bind.source != p.slots[k.first_slot + i].source) return false;
            if (bind.source == AGES_DEFORM_BIND_MESH_STREAM &&
                (bind.id < 1 || bind.id > AGES_DEFORM_STREAM_MORPH_DELTAS))
                return false;
            if (bind.source == AGES_DEFORM_BIND_INSTANCE_BUFFER && bind.id >= p.buffers.size()) return false;
        }
        if (!range_ok(d.first_constant, d.constant_count, p.constants.size())) return false;
        for (uint32_t i = 0; i < d.constant_count; ++i)
            if (!constant_ok(p, p.constants[d.first_constant + i], k.constant_size)) return false;
    }
    return true;
}

ages_result read_chunks(BlobReader& r, Program& out)
{
    uint32_t seen = 0;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        ages_result result = AGES_OK;
        uint32_t bit = 0;
        switch (chunk.tag) {
            case kHead: bit = 0; result = r.get(&out.di_mask); break;
            case kKern: bit = 1; result = read_into(r, out.kernels); break;
            case kSlot: bit = 2; result = read_into(r, out.slots); break;
            case kDisp: bit = 3; result = read_into(r, out.dispatches); break;
            case kBind: bit = 4; result = read_into(r, out.binds); break;
            case kCons: bit = 5; result = read_into(r, out.constants); break;
            case kBuff: bit = 6; result = read_into(r, out.buffers); break;
            case kVars: bit = 7; result = read_into(r, out.variables); break;
            case kMask: bit = 8; result = read_into(r, out.masks); break;
            case kLits: bit = 9; result = read_into(r, out.literals); break;
            case kExpr: bit = 10; result = read_into(r, out.expr_ops); break;
            case kText: bit = 11; result = read_into(r, out.text); break;
            default:
                if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
                continue;
        }
        if (result != AGES_OK) return result;
        if (chunk.version != 1 || (seen & (1u << bit))) return AGES_ERR_CORRUPT_DATA;
        seen |= 1u << bit;
    }
    return seen == kAllChunks ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result program_write(Host host, const Program& program, const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(host, "deform", AGES_DEFORM_PROGRAM_FORMAT);
    w.begin_chunk(kHead, 1, AGES_CHUNK_REQUIRED);
    w.put(program.di_mask);
    w.end_chunk();
    write_array(w, kKern, program.kernels);
    write_array(w, kSlot, program.slots);
    write_array(w, kDisp, program.dispatches);
    write_array(w, kBind, program.binds);
    write_array(w, kCons, program.constants);
    write_array(w, kBuff, program.buffers);
    write_array(w, kVars, program.variables);
    write_array(w, kMask, program.masks);
    write_array(w, kLits, program.literals);
    write_array(w, kExpr, program.expr_ops);
    write_array(w, kText, program.text);
    return w.finish(out);
}

ages_result program_read(Host host, const void* blob, uint64_t blob_size, Program& out)
{
    out.init(host);
    BlobReader r;
    ages_result result = r.open(blob, blob_size, "deform");
    if (result != AGES_OK) return result;
    if (r.schema() != AGES_DEFORM_PROGRAM_FORMAT) return AGES_ERR_CORRUPT_DATA;
    result = read_chunks(r, out);
    if (result == AGES_OK && !program_is_sound(out)) result = AGES_ERR_CORRUPT_DATA;
    if (result != AGES_OK) out.reset();
    return result;
}

}  // namespace deform
}  // namespace ages
