// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Instances (DESIGN sections 4.3, 6.4, 6.5). One instance is one fixed slot in the
// context's table plus an arena: a single allocation holding every slot value, op
// state, queue and pointer table. A live update builds a new arena; the audio thread
// switches to it at a block boundary and marks the old one retired.
//
// Threads: the audio thread owns an arena's contents from publication on. The control
// thread only writes the queue ring (producer side) and `next`.
#ifndef AGES_AG_INSTANCE_HPP
#define AGES_AG_INSTANCE_HPP

#include "ag/trigger.hpp"
#include "src/node_runtime.hpp"
#include "src/plan.hpp"

namespace ages {
namespace ag {

constexpr uint32_t kBlockEvents = 256;          // events one block can hold
constexpr uint32_t kMaxCommandCapacity = 65536;

// A queued command (ages_ag_command without the handle).
struct Command {
    uint64_t at_frame;
    uint64_t bits;
    int32_t kind;
    uint32_t index;
    int32_t type;
    uint32_t _pad0;
};

struct Probe {
    uint64_t uid; // node, 0 = off
    uint32_t output;
    uint32_t _pad0;
};

// The instance's clock and bookkeeping (saved).
struct CoreState {
    uint64_t block_start;     // frames computed so far
    uint64_t frames_rendered; // frames handed to the host
    uint64_t seed;
    int32_t status;           // AGES_AG_STATUS_* of the computed blocks
    int32_t overflow_pos;     // next unread frame of the overflow block (block_frames: none left)
    int32_t overflow_valid;   // frames of the overflow block that are real audio
    uint32_t pending_count;
    uint32_t event_count;     // events of the overflow block
    uint32_t dropped;         // commands lost since the last report
    Probe probes[AGES_AG_MAX_PROBES];
};

struct Arena {
    void* memory; // the host allocation; the arena starts at the next 64-byte boundary
    Plan* plan;
    Arena* older;     // control thread: the arena this one replaces, until collected
    Arena* next;      // atomic: set by the control thread on a live update
    uint32_t retired; // atomic: the audio thread has moved on
    uint32_t capacity; // command queue entries the host asked for
    uint64_t bytes;
    Settings settings;

    CoreState* core;
    uint8_t** slot_ptr;       // per plan slot
    uint64_t* slot_bytes;     // per plan slot
    uint32_t* slot_capacity;  // per plan slot (array elements)
    const void** in_ptrs;     // per node input
    void** out_ptrs;          // per node output
    NodeRuntime* node_rt;     // per node
    uint8_t** state_ptr;      // per node
    uint64_t* state_bytes;    // per node
    uint8_t* fade;            // per node: fade audio outputs in over the next block
    uint64_t* watch_last;     // per graph output (saved)
    uint8_t* watch_has;       // per graph output (saved)
    float* overflow;          // block_frames * plan->channels, interleaved (saved)
    ages_ag_event* events;    // [kBlockEvents], frames relative to the block, sorted (saved)
    Command* pending;         // [ring_size], sorted by at_frame, stable (saved)
    Command* ring;            // [ring_size], SPSC control -> audio
    uint32_t ring_size;       // a power of two >= capacity
    uint32_t ring_head;       // atomic: consumer (audio)
    uint32_t ring_tail;       // atomic: producer (control)

    // Migration record (set by the control thread on the new arena of a live update;
    // all index the replaced arena's plan).
    uint32_t* node_from;      // per node, AGES_AG_NONE = fresh
    uint32_t* input_from;     // per graph input
    uint32_t* input_to;       // per graph input of the replaced plan
    uint32_t* output_to;      // per graph output of the replaced plan
};

struct InstanceSlot {
    uint64_t id;              // atomic: the live handle, 0 = free
    Arena* active;            // atomic: what the audio thread renders
    Arena* latest;            // control thread: the newest arena (commands go here)
    uint64_t frames_rendered; // atomic, published after each render
    int32_t status;           // atomic
    uint32_t graph;           // index in the graph table
    uint64_t seed;            // control thread: the instance's PRNG seed
    ages_ag_instance_desc desc;
};

// ---- arena.cpp ------------------------------------------------------------------
// MAIN. Allocate and initialise an arena for `plan` (adds a plan reference). The
// seed of the instance is `seed`. `replaces` is the plan of the arena this one will
// take over from (live update), or null. Fails if a node's init fails.
ages_result arena_create(const Host& host, Plan* plan, BufferRegistry& buffers, uint32_t sample_rate,
                         uint32_t block_frames, uint32_t command_capacity, uint64_t seed, const Plan* replaces,
                         Arena** out);
// MAIN: release buffer holds and the plan reference, free the memory.
void arena_destroy(const Host& host, Arena* arena);
// MAIN: record how `to` takes over from `from` (stored in `to`).
void arena_map(Arena& to, const Arena& from);
// AUDIO (or MAIN while fenced): carry state from `from` into `to` per the record.
void arena_migrate(Arena& to, Arena& from);
// AUDIO: AGES_AG_CMD_RESET; `play` fires the PLAY input again.
void arena_reset(Arena& a, bool play);
// The context pointers of node `n` for the block starting at core->block_start.
OpContext arena_context(Arena& a, uint32_t n);
// AUDIO (or MAIN while fenced): follow `next` to the newest arena, migrating into
// it, and mark the left ones retired. Returns the arena now active.
Arena* arena_switch(InstanceSlot& slot, Arena* a);
// A node that kept its state must not see its "fire on start" constants again.
void arena_quiet_constants(Arena& a, uint32_t node);
// Append an event of the current block (frame relative to it), keeping frame order.
void arena_add_event(Arena& a, int32_t kind, uint32_t index, uint32_t frame, int32_t type, uint64_t bits);
// AUDIO (or MAIN while fenced): move queued commands into the pending list.
void arena_drain_ring(Arena& a);
// Insert into the sorted pending list; false (and counted) if it is full.
bool arena_add_pending(Arena& a, const Command& c);

} // namespace ag
} // namespace ages

#endif
