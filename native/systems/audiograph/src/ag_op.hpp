// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// ag_op.hpp - the op framework: how a node of the catalogue declares its vertices,
// sizes and initialises its state inside an instance arena, and runs per block.
// Lead contract (docs/systems/audiograph/DESIGN.md section 6). Internal C++ only:
// never crosses the ABI. Ported ops (epic/nodes/) include this; the runtime in src/
// implements the few functions declared at the bottom.
//
// The three rules every op follows:
//  1. Position-independent state. An op's state is one block of the instance arena
//     that holds no pointer: buffers it owns are Rel<T> offsets from the op's own
//     state base. The runtime saves and migrates that block as raw bytes (hot swap,
//     live graph update), so it may move to another address between two blocks.
//  2. Real-time execute. execute/reset/post_execute/migrate run on the audio thread:
//     no allocation, no lock, no host callback, no static mutable data.
//  3. 5.9 semantics. An op advances its own TRIGGER outputs at the start of its
//     execute (as 5.9 operators do); the runtime advances triggers it owns.
#ifndef AGES_AG_OP_HPP
#define AGES_AG_OP_HPP

#include <stdint.h>

#include "ages/ages_audiograph.h"

namespace ages {
namespace ag {

struct Trigger; // epic/include/ag/trigger.hpp

// ---- settings ------------------------------------------------------------------
struct Settings {
    int32_t sample_rate;  // Hz
    int32_t block_frames; // frames per block, multiple of AGES_AG_BLOCK_ALIGN
    float block_rate;     // actual blocks per second (sample_rate / block_frames)
    uint32_t _pad0;
};

// ---- slot value types (what an input or output pointer points at) ---------------
//   AUDIO    float[block_frames], 16-byte aligned
//   TRIGGER  Trigger
//   FLOAT    float          INT32, ENUM  int32_t        BOOL  int32_t (0 or 1)
//   TIME     double (seconds)                           BUFFER BufferSlot
//   STRING   StringSlot (constructor inputs only)
//   ARRAY    ArrayHeader followed by `capacity` elements (4 or 8 bytes each)
struct BufferSlot {
    uint64_t id; // registered buffer id, 0 = none
};
struct StringSlot {
    uint32_t offset; // graph string table offset
    uint32_t length; // bytes, without the NUL
};
struct ArrayHeader {
    uint32_t count;
    uint32_t capacity;
    template <typename T> T* data() { return reinterpret_cast<T*>(this + 1); }
    template <typename T> const T* data() const { return reinterpret_cast<const T*>(this + 1); }
};

// ---- position-independent references --------------------------------------------
// An offset from a base the owner passes in (for op state: the op's state base).
template <typename T>
struct Rel {
    uint32_t offset; // bytes from base
    uint32_t count;  // elements
    T* get(void* base) const { return reinterpret_cast<T*>(static_cast<uint8_t*>(base) + offset); }
    const T* get(const void* base) const { return reinterpret_cast<const T*>(static_cast<const uint8_t*>(base) + offset); }
};

// Carves an op's state block at init/state_size time. Call the same sequence of
// take() in state_size (base null: measures) and in init (base set: assigns).
struct Carver {
    uint8_t* base;   // null while measuring
    uint64_t used;   // bytes so far (the op's state struct itself is taken first)
    uint64_t limit;  // bytes available when assigning

    template <typename T>
    Rel<T> take(uint32_t count, uint32_t align = 16)
    {
        used = (used + (align - 1)) & ~(uint64_t)(align - 1);
        Rel<T> r{(uint32_t)used, count};
        used += (uint64_t)count * sizeof(T);
        if (base && count) {
            uint8_t* p = base + r.offset;
            for (uint64_t i = 0; i < (uint64_t)count * sizeof(T); ++i) p[i] = 0;
        }
        return r;
    }
    bool ok() const { return base == nullptr || used <= limit; }
};

// ---- what a saved state may leave out ----------------------------------------------
// Byte ranges of an op's state block that restoring does not need: scratch buffers
// and history nothing can reach any more. state_save leaves them out and state_load
// zeroes them. A range that does not fit the list is saved like the rest.
struct StateHole {
    uint32_t offset, bytes;
};
struct StateHoles {
    static constexpr uint32_t kMax = 64;
    uint32_t count = 0;
    StateHole hole[kMax];

    void add(uint32_t offset, uint32_t bytes)
    {
        if (bytes && count < kMax) hole[count++] = {offset, bytes};
    }
    template <typename T> void add(const Rel<T>& r) { add(r.offset, r.count * (uint32_t)sizeof(T)); }
    // `num` <= r.count elements of a ring, from element `from`, wrapping.
    template <typename T> void add_ring(const Rel<T>& r, uint32_t from, uint32_t num)
    {
        const uint32_t first = num < r.count - from ? num : r.count - from;
        add(r.offset + from * (uint32_t)sizeof(T), first * (uint32_t)sizeof(T));
        add(r.offset, (num - first) * (uint32_t)sizeof(T));
    }
};

// ---- literals and constructor values ---------------------------------------------
struct LiteralView {
    int32_t type;           // AGES_AG_TYPE_* (with ARRAY)
    uint32_t count;
    uint64_t bits;          // scalar value
    const void* array_data; // array elements, or null
};

// ---- the op descriptor -------------------------------------------------------------
struct OpVertex {
    const char* name;         // stable vertex name (its ages_name_id is the vertex id)
    const char* display_name;
    const char* description;
    int32_t type;             // AGES_AG_TYPE_*
    uint32_t enum_id;         // ENUM only (ages_name_id of the enum name)
    uint32_t flags;           // AGES_AG_VERTEX_CONSTRUCTOR, AGES_AG_VERTEX_ADVANCED
    uint32_t _pad0;
    uint64_t default_bits;    // default value (bits encoding as in ages_audiograph.h)
};

// Everything init and state_size may read. Input pointers are valid; reference
// inputs hold their first-block value, constructor inputs their final value.
struct OpCreate {
    const Settings* settings;
    const void* const* inputs; // one per input vertex, slot pointers (see slot value types)
    LiteralView config;        // the node's config literal (type NONE if absent)
    uint64_t seed;             // per node: mix of the instance seed and the node uid
    uint64_t node_uid;
    void* runtime;             // opaque; for string_at
    uint64_t bound_inputs;     // bit i: input i has a binding other than its default
                               // (5.9 IsVertexBound); inputs 64 and up read as unbound
};

// What execute and the other per-block functions get. Rebuilt by the runtime after
// every create, state_load and migration; never saved.
struct OpContext {
    void* state;               // this op's state block (Rel<> base)
    const void* const* inputs; // per input vertex: slot pointer (read only)
    void* const* outputs;      // per output vertex: slot pointer (written by this op only)
    const Settings* settings;
    uint64_t block_start_frame; // instance frame of this block's first frame
    void* runtime;             // opaque; pass to the runtime helpers below
    // OpCreate::bound_inputs of the graph being run. A live update can rewire a node
    // that keeps its state, so ops that care read it here, not what init cached.
    uint64_t bound_inputs;
};

struct OpDesc {
    const char* name;          // "ages.osc.sine.audio"; kind id = ages_name_id(name)
    const char* base_name;     // "ages.osc.sine"
    const char* variant;       // "audio", "float", "stereo.4", or ""
    const char* display_name;
    const char* category;
    const char* description;
    uint32_t op_version;       // interface version; inputs only ever appended
    uint32_t flags;            // AGES_AG_OP_*
    uint32_t state_version;    // layout version of the state block
    uint32_t state_align;      // alignment of the state block (16 by default)
    const OpVertex* inputs;
    uint32_t input_count;
    uint32_t output_count;
    const OpVertex* outputs;

    // MAIN, pure: bytes of the state block for these settings and constructor values
    // (the state struct plus every Carver::take). 0 = stateless.
    uint64_t (*state_size)(const OpCreate& create);
    // MAIN at instance_create (and when a live update gives a node fresh state):
    // construct the state in ctx.state (already zeroed). Clamp bad constructor values
    // as 5.9 does; fail only on an impossible request (AGES_ERR_INVALID_ARG).
    ages_result (*init)(const OpCreate& create, const OpContext& ctx);
    // AUDIO: one block. Reads inputs, writes every output.
    void (*execute)(const OpContext& ctx);
    // AUDIO, optional: back to the state right after init (AGES_AG_CMD_RESET, 5.9 Reset).
    void (*reset)(const OpContext& ctx);
    // AUDIO, optional: after every op of the block executed (5.9 PostExecute), reverse order.
    void (*post_execute)(const OpContext& ctx);
    // AUDIO or MAIN, optional: adopt a state block written by another state_version
    // (old bytes, old size). Return false to start fresh (NODE_RESET event, logged).
    bool (*migrate)(const OpContext& ctx, uint32_t old_state_version, const void* old_state, uint64_t old_size);
    // MAIN (audio stopped), optional: the ranges of ctx.state a restore can do
    // without. Must give the same ranges for a restored state as for the saved one.
    void (*state_holes)(const OpContext& ctx, StateHoles* out) = nullptr;
};

struct EnumEntryDesc {
    int32_t value;
    uint32_t _pad0;
    const char* name;
    const char* display_name;
};

struct EnumDesc {
    const char* name;          // enum id = ages_name_id(name), e.g. "ages.enum.filter_type"
    const EnumEntryDesc* entries;
    uint32_t entry_count;
    uint32_t _pad0;
};

// ---- catalogue tables ------------------------------------------------------------------
// Each owner defines its table in one .cpp as constant arrays (constant
// initialisation only: no static constructors). The runtime concatenates them in
// this order: core (src/ops_core.cpp, Track A), effects (epic/nodes/ops_fx.cpp,
// Track B), generators and control (epic/nodes/ops_gen.cpp, Track C).
struct OpTable {
    const OpDesc* const* ops;
    uint32_t op_count;
    uint32_t _pad0;
    const EnumDesc* const* enums;
    uint32_t enum_count;
    uint32_t _pad1;
};
extern const OpTable g_ops_core;
extern const OpTable g_ops_fx;
extern const OpTable g_ops_gen;

// ---- runtime helpers ops may call (implemented in src/, audio-safe) --------------------
struct PcmView {
    const void* frames;
    uint64_t frame_count;
    uint32_t channels;
    uint32_t sample_rate;
    int32_t format;            // AGES_AG_PCM_*
    uint32_t cue_count;
    const ages_ag_cue* cues;
};

// Take a use of buffer `id` (wave players, on a change of their BUFFER input). False
// if it is not registered. Every successful acquire is paired with a release.
bool buffer_acquire(void* runtime, uint64_t id, PcmView* out);
void buffer_release(void* runtime, uint64_t id);
// Constructor time only: UTF-8 bytes of a STRING value (not NUL-terminated).
const char* string_at(void* runtime, StringSlot s);
// Deterministic PRNG for ops (xoshiro128** from ages_core, seeded per node).
struct Rng {
    uint32_t s[4];
};
void rng_seed(Rng* rng, uint64_t seed);
uint32_t rng_next(Rng* rng);
float rng_unit(Rng* rng); // [0, 1)

} // namespace ag
} // namespace ages

#endif
