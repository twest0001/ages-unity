// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The runtime helpers declared at the bottom of ag_op.hpp. All are audio-safe.
#include "ages/core/rng.hpp"
#include "src/node_runtime.hpp"

namespace ages {
namespace ag {

// A use succeeds only if the buffer is registered and the node has room to record it
// (kNodeBufferHolds at once).
bool buffer_acquire(void* runtime, uint64_t id, PcmView* out)
{
    NodeRuntime* node = static_cast<NodeRuntime*>(runtime);
    if (!node || !node->buffers || !id) return false;
    for (uint32_t i = 0; i < node->hold_capacity; ++i) {
        if (node->holds[i]) continue;
        if (!node->buffers->acquire(id, out)) return false;
        node->holds[i] = id;
        return true;
    }
    return false;
}

// Releasing an id the node does not hold does nothing.
void buffer_release(void* runtime, uint64_t id)
{
    NodeRuntime* node = static_cast<NodeRuntime*>(runtime);
    if (!node || !id) return;
    for (uint32_t i = 0; i < node->hold_capacity; ++i) {
        if (node->holds[i] != id) continue;
        node->holds[i] = 0;
        node->buffers->release(id);
        return;
    }
}

void node_release_holds(NodeRuntime& node)
{
    for (uint32_t i = 0; i < node.hold_capacity; ++i) {
        if (!node.holds[i]) continue;
        node.buffers->release(node.holds[i]);
        node.holds[i] = 0;
    }
}

const char* string_at(void* runtime, StringSlot s)
{
    const NodeRuntime* node = static_cast<const NodeRuntime*>(runtime);
    if (!node || !node->strings || s.offset >= node->string_bytes || s.length >= node->string_bytes - s.offset)
        return "";
    return node->strings + s.offset;
}

static_assert(sizeof(Rng) == sizeof(::ages::Rng), "ag::Rng stores an ages::Rng");

void rng_seed(Rng* rng, uint64_t seed)
{
    const ::ages::Rng r(seed);
    __builtin_memcpy(rng->s, r.s, sizeof rng->s);
}

uint32_t rng_next(Rng* rng)
{
    ::ages::Rng r;
    __builtin_memcpy(r.s, rng->s, sizeof r.s);
    const uint32_t v = r.next();
    __builtin_memcpy(rng->s, r.s, sizeof r.s);
    return v;
}

float rng_unit(Rng* rng) { return float(rng_next(rng) >> 8) * (1.0f / 16777216.0f); }

} // namespace ag
} // namespace ages
