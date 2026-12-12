// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DESIGN.md section 12, node side: the node kind table, the task context and the
// sinks a node writes to. NodeKind and TaskCtx are exactly as in section 12; the
// rest are the helper types it names.
//
// Phases. prepare -> run_slice x slice_count -> finish; each phase is its own
// wave step, all RANGE. A node with no prepare and no finish gets run_slice(ctx, 0)
// once. publish/deactivate/add_batch/push_ray are for single-item phases only
// (prepare, finish, or run_slice when slice_count == 1); concurrent slices write
// to their own parts of task_state.
//
// Queries. A step that returns NeedQueries waits for the answers, then the next
// phase runs: after prepare the slices, after the slices finish (a node without
// finish must not return NeedQueries from run_slice). finish that returns
// NeedQueries runs again once the new queries are answered.
#ifndef AGES_PCG_IFACE_NODE_HPP
#define AGES_PCG_IFACE_NODE_HPP

#include <stdint.h>
#include <string.h>

#include "ages/ages_pcg_graph.h"
#include "ages/core/array.hpp"
#include "src/iface/pcg_data.hpp"

namespace ages {
namespace pcg {

struct StringTable;

// ---- pins and kinds ----------------------------------------------------------
// In a pins_for() result, label 0 means "match this pin by position among the
// node's pins of that direction" (dynamic pins such as switch options).
struct PinSpec {
    uint32_t label;
    uint32_t direction;
    uint32_t data_mask;
    uint32_t flags;
};

enum : uint32_t {  // NodeKind::flags
    NODE_USES_SEED = 1,
    NODE_CONTENT_CRC = 2,
    NODE_SPLITTABLE = 4,
    NODE_HOST_QUERIES = 8,
    NODE_NO_CACHE = 16,
    NODE_SPAWNER = 32,
    NODE_CONTROL_FLOW = 64,
    NODE_DYNAMIC_PINS = 128,
};
enum class Step : uint32_t { Done, NeedQueries, Error };

// ---- strings and blob sections ----------------------------------------------
// The view a node has of its graph blob (string and settings sections) and of the
// world's interned strings. A string id is ages_name_id of the text.
struct Strings {
    static constexpr uint32_t kMaxLocal = 8;
    static constexpr uint32_t kLocalBit = 0x80000000u;

    const char* section = nullptr;  // graph string section
    uint64_t section_size = 0;
    const uint8_t* settings = nullptr;  // graph settings section
    uint64_t settings_size = 0;
    StringTable* table = nullptr;  // world table; null while validating
    const char* local[kMaxLocal] = {};  // per-task override strings
    uint32_t local_count = 0;

    // Text at a string offset of a settings field; null for AGES_PCG_NONE or a bad
    // offset. The blob's string section is NUL-terminated (checked at registration).
    const char* at(uint32_t offset) const
    {
        if (offset == AGES_PCG_NONE) return nullptr;
        if (offset & kLocalBit) {
            const uint32_t i = offset & ~kLocalBit;
            return i < local_count ? local[i] : nullptr;
        }
        return offset < section_size ? section + offset : nullptr;
    }
    // An array a settings field refers to by offset; null when out of range or
    // misaligned. `align` is a power of two <= 8.
    const void* data(uint64_t offset, uint64_t bytes, uint32_t align) const
    {
        if (offset > settings_size || bytes > settings_size - offset || (offset & (align - 1u))) return nullptr;
        return settings + offset;
    }
    // Make an override string addressable as a string offset (NONE when full).
    // `text` must outlive the task (use text() of an interned id).
    uint32_t add_local(const char* text)
    {
        if (!text || local_count == kMaxLocal) return AGES_PCG_NONE;
        local[local_count] = text;
        return kLocalBit | local_count++;
    }
    // Thread-safe. Returns ages_name_id(utf8), remembering the text.
    uint32_t intern(const char* utf8) const;
    // Thread-safe. The same for `length` bytes of `utf8` (not NUL-terminated).
    uint32_t intern(const char* utf8, uint32_t length) const;
    // Thread-safe. The text of an interned id, or null. The pointer stays valid
    // for the life of the world.
    const char* text(uint32_t id) const;
};

// ---- per-worker scratch ------------------------------------------------------
// Bump arena, valid until the current work item returns.
class Scratch {
public:
    Scratch() = default;
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    ~Scratch() { release(); }
    void init(ages::Host host)
    {
        release();
        host_ = host;
        blocks_.init(host, AGES_MEM_TEMP);
    }
    void* alloc_bytes(uint64_t bytes, uint64_t align)
    {
        if (bytes == 0 || bytes > (1ull << 40)) return nullptr;
        for (; current_ < blocks_.size(); ++current_, used_ = 0) {
            const Block& b = blocks_[current_];
            const uint64_t at = (used_ + (align - 1)) & ~(align - 1);
            if (at <= b.size && bytes <= b.size - at) {
                used_ = at + bytes;
                return b.mem + at;
            }
        }
        Block b;
        b.size = bytes > kBlockBytes ? bytes : kBlockBytes;
        b.mem = static_cast<uint8_t*>(host_.alloc_bytes(b.size, 64, AGES_MEM_TEMP));
        if (!b.mem) return nullptr;
        if (!blocks_.push(b)) {
            host_.free(b.mem);
            return nullptr;
        }
        current_ = blocks_.size() - 1;
        used_ = bytes;
        return b.mem;
    }
    template <class T>
    T* alloc(uint64_t count)
    {
        if (count > (1ull << 40) / sizeof(T)) return nullptr;
        return static_cast<T*>(alloc_bytes(count * sizeof(T), alignof(T) > 8 ? alignof(T) : 8));
    }
    void reset()
    {
        current_ = 0;
        used_ = 0;
    }
    void release()
    {
        for (const Block& b : blocks_) host_.free(b.mem);
        blocks_.reset();
        reset();
    }

private:
    static constexpr uint64_t kBlockBytes = 1u << 18;
    struct Block {
        uint8_t* mem;
        uint64_t size;
    };
    ages::Host host_;
    ages::Array<Block> blocks_;
    uint32_t current_ = 0;
    uint64_t used_ = 0;
};

// ---- outputs ------------------------------------------------------------------
// out_pin = index among the kind's OUT pins, in pin-table order.
struct Published {
    uint32_t pin;
    uint32_t _pad;
    Data* data;
};
struct OutputSink {
    ages::Array<Published> items;
    ages::Array<Data*> retained;
    uint64_t inactive_mask = 0;
    uint32_t pin_count = 0;

    void init(ages::Host host, uint32_t pins)
    {
        items.init(host);
        retained.init(host);
        inactive_mask = 0;
        pin_count = pins;
    }
    // Order of publishes on a pin is the order of the data. False (bad pin or out
    // of memory) leaves the item with the caller.
    bool publish(uint32_t out_pin, Data* d)
    {
        return d && out_pin < pin_count && items.push(Published{out_pin, 0, d});
    }
    // No data will ever flow on this pin: dependants may be culled.
    void deactivate(uint32_t out_pin)
    {
        if (out_pin < 64) inactive_mask |= 1ull << out_pin;
    }
    // A published item holds a reference to `child` (see pcg_data.hpp).
    bool retain(Data* child) { return child && retained.push(child); }
};

// ---- host queries -------------------------------------------------------------
struct QuerySink {
    ages::Array<ages_pcg_query> queries;           // query_id is assigned by the runtime
    ages::Array<ages_pcg_query_result> answers;    // parallel to queries
    ages::Array<uint8_t> answered;

    void init(ages::Host host)
    {
        queries.init(host);
        answers.init(host);
        answered.init(host);
    }
    // Append `n` blank queries and return the first index, or AGES_PCG_NONE. Slices
    // then fill them with set_ray, so the order never depends on scheduling.
    uint32_t reserve(uint32_t n)
    {
        const uint32_t first = queries.size();
        if (n > 0x7FFFFFFFu - first || !queries.resize(first + n) || !answers.resize(first + n) ||
            !answered.resize(first + n))
            return AGES_PCG_NONE;
        return first;
    }
    void set_ray(uint32_t index, const ages_pcg_dvec3& origin, const ages_vec3& unit_direction, double max_distance,
                 uint32_t layer_mask, uint32_t flags)
    {
        if (index >= queries.size()) return;
        ages_pcg_query& q = queries[index];
        q.kind = AGES_PCG_QUERY_RAY;
        q.layer_mask = layer_mask;
        q.origin = origin;
        q.direction = unit_direction;
        q.flags = flags;
        q.max_distance = max_distance;
    }
    uint32_t push_ray(const ages_pcg_dvec3& origin, const ages_vec3& unit_direction, double max_distance,
                      uint32_t layer_mask, uint32_t flags)
    {
        const uint32_t i = reserve(1);
        if (i != AGES_PCG_NONE) set_ray(i, origin, unit_direction, max_distance, layer_mask, flags);
        return i;
    }
    uint32_t count() const { return queries.size(); }
    // In push order; null until answered.
    const ages_pcg_query_result* result(uint32_t index) const
    {
        return index < answered.size() && answered[index] ? &answers[index] : nullptr;
    }
};

// ---- spawning -------------------------------------------------------------------
// Instances of one selector entry. The sink copies everything. Instances with a
// negative-determinant scale are split into a reverse-culling batch by the sink.
struct SpawnInstances {
    uint32_t entry_index;
    uint32_t sub_index;  // 0 unless the node keeps its inputs apart (merge_inputs 0)
    uint64_t asset_id;
    int32_t kind;        // AGES_PCG_BATCH_*
    uint32_t count;
    uint32_t custom_float_count;  // per instance, <= AGES_PCG_MAX_CUSTOM_FLOATS
    uint32_t _pad;
    const ages_pcg_dtransform* transforms;
    const float* custom;      // count * custom_float_count, or null when that is 0
    const int32_t* seeds;     // count, or null (zeros)
    ages_pcg_dbox local_bounds;  // asset bounds, for the batch's world bounds
};
struct SpawnBlock;  // owned copy; runtime only
struct SpawnSink {
    ages::Host host;
    ages::Array<SpawnBlock*> blocks;
    // False on bad arguments or out of memory. Calls with the same entry and sub
    // index append to one batch, in call order.
    bool add_batch(const SpawnInstances& instances);
};

// ---- diagnostics --------------------------------------------------------------
struct DiagSink {
    ages::Array<ages_pcg_diag> list;
    uint32_t node_index = AGES_PCG_NONE;
    uint32_t lock = 0;
    uint32_t errors = 0;

    // Thread-safe. severity AGES_LOG_WARN / AGES_LOG_ERROR, code AGES_PCG_DIAG_*,
    // pin_index = blob-independent index in the kind's pin table, or AGES_PCG_NONE.
    void report(int32_t severity, int32_t code, uint32_t pin_index, const char* fmt, ...) AGES_PRINTF_ATTR(5, 6);
};

// ---- cell context ----------------------------------------------------------------
// A source that overlaps the cell (or has no position), in source-id order. The
// item's tags are the source's tags.
struct SourceRef {
    uint64_t source_id;
    int32_t kind;  // AGES_PCG_SOURCE_*
    uint32_t _pad;
    Data* data;
};
// A graph parameter after the generator's override, in output layout (STRING: a
// string id; resolve with Strings::text).
struct ParamValue {
    uint32_t name_id;
    int32_t type;  // AGES_PCG_ATTR_*
    const void* value;
};
// Unbounded directions of a cell box.
constexpr double kFarAway = 1e30;
struct CellInfo {
    ages_pcg_cell_key key;
    double cell_size;  // grid size in host units, 0 = unpartitioned
    // World AABB of the cell's slab, kFarAway where unbounded (unpartitioned, or
    // up in 2D grids). Use contains() to decide which cell owns a position.
    ages_pcg_dbox cell_box;
    ages_pcg_dbox bounds;  // AABB of generator box intersected with the cell box
    ages_pcg_dtransform generator_transform;
    ages_pcg_dvec3 generator_half_extents;  // local
    int32_t generator_seed;
    uint32_t _pad0;
    double seed_quantum;  // host units
    const SourceRef* sources;
    uint32_t source_count;
    uint32_t param_count;
    const ParamValue* params;

    // Half-open ownership along the host's right/forward(/up) axes, so adjacent
    // cells never both keep a point.
    bool contains(const ages_space& space, const ages_pcg_dvec3& p) const
    {
        if (cell_size <= 0.0) return true;
        const ages_vec3* axes[3] = {&space.right, &space.forward, &space.up};
        const int32_t k[3] = {key.x, key.y, key.z};
        const int n = (cell_box.max.x < kFarAway && cell_box.max.y < kFarAway && cell_box.max.z < kFarAway) ? 3 : 2;
        for (int i = 0; i < n; ++i) {
            const double t = p.x * axes[i]->x + p.y * axes[i]->y + p.z * axes[i]->z;
            if (__builtin_floor(t / cell_size) != double(k[i])) return false;
        }
        return true;
    }
};

// ---- task context -------------------------------------------------------------
struct InputPin {
    uint32_t label;       // the kind's pin label
    uint32_t count;       // data items
    Data* const* items;   // edge order, then publish order
};

// Optional: what TaskCtx::task_state points to, so a cancelled task can be freed.
// Derive node state from it and set destroy; finish frees the state itself and
// resets task_state to null.
struct TaskState {
    void (*destroy)(TaskState*, ages::Host&);
};

struct TaskCtx;

struct NodeKind {
    int32_t kind;
    uint32_t version;
    uint32_t flags;
    uint32_t settings_size;        // sizeof the current settings struct
    const void* default_settings;  // used to fill missing trailing fields
    const PinSpec* pins;
    uint32_t pin_count;  // static pins (dynamic: pins_for)
    const char* name;    // "SurfaceSampler": default-seed hash, logs
    bool (*validate)(const void* settings, const Strings&, DiagSink&);
    uint32_t (*pins_for)(const void* settings, PinSpec* out, uint32_t cap);  // DYNAMIC_PINS
    float (*influence)(const void* settings, const ages_space&);             // section 5.2 margin
    Step (*prepare)(TaskCtx&);                                               // may set ctx.slice_count, issue queries
    Step (*run_slice)(TaskCtx&, uint32_t slice);
    Step (*finish)(TaskCtx&);  // merge slices, publish outputs
};

struct TaskCtx {  // one per task, owned by the executor
    ages::Host* host;
    const ages_space* space;
    Strings* strings;
    const void* settings;  // after overrides, full current size
    int32_t seed;          // effective node seed (section 6)
    const InputPin* inputs;
    uint32_t input_count;  // one per IN pin of the kind's pin table
    OutputSink* out;
    uint32_t slice_count;  // set by prepare (default 1)
    void* task_state;      // node-owned, see TaskState
    Scratch* scratch;      // per-worker bump arena, valid until the item returns
    QuerySink* queries;
    SpawnSink* spawn;
    DiagSink* diag;
    const CellInfo* cell;
};

// ---- registry -----------------------------------------------------------------
// Replace one settings field (at `field_offset` of the kind's struct) with the
// first value of `param`. A selector or string field takes
// strings.add_local(strings.text(id)). False = the value cannot be used.
typedef bool (*OverrideFn)(int32_t kind, void* settings, uint32_t field_offset, const Data* param, Strings& strings,
                           DiagSink& diag);
// Cell priority, larger first. distance_cells >= 0; dot is the cosine between the
// source's view direction and the direction to the cell.
typedef float (*PriorityFn)(double distance_cells, int has_direction, double dot);
// The effective seed of a node that uses seeds, from the node's and the
// generator's seeds (DESIGN.md section 6).
typedef int32_t (*SeedFn)(int32_t node_seed, int32_t generator_seed);

struct NodeRegistry {
    static constexpr uint32_t kMaxKinds = 128;
    NodeKind kinds[kMaxKinds];
    uint32_t count = 0;
    OverrideFn apply_override = nullptr;  // needed for override pins
    PriorityFn priority = nullptr;        // null = nearest first
    SeedFn node_seed = nullptr;           // null = a plain hash (not the ported rule)

    // Replaces a kind with the same number. The pin table and defaults must be
    // static data.
    bool add(const NodeKind& k)
    {
        for (uint32_t i = 0; i < count; ++i) {
            if (kinds[i].kind == k.kind) {
                kinds[i] = k;
                return true;
            }
        }
        if (count == kMaxKinds) return false;
        kinds[count++] = k;
        return true;
    }
    const NodeKind* find(int32_t kind) const
    {
        for (uint32_t i = 0; i < count; ++i)
            if (kinds[i].kind == kind) return &kinds[i];
        return nullptr;
    }
};

void register_nodes(NodeRegistry&);  // defined in epic/nodes/registry.cpp

}  // namespace pcg
}  // namespace ages

#endif
