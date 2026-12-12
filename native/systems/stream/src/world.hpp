// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One streaming world: per-cell runtime state on a registered layout, and the
// scratch of the current frame. DESIGN.md §4.2 and §5.
#ifndef AGES_STREAM_WORLD_HPP
#define AGES_STREAM_WORLD_HPP

#include "ages/ages_stream.h"
#include "ages/core/handle_pool.hpp"
#include "epic/cell_priority.hpp"
#include "epic/proxy_visibility.hpp"
#include "epic/stream_shapes.hpp"
#include "epic/stream_velocity.hpp"
#include "src/bitset.hpp"
#include "src/layout.hpp"

namespace ages {
namespace stream {

constexpr uint32_t kMaxWorlds = 64;
constexpr uint32_t kMaxSources = 64;
constexpr uint32_t kMaxShapes = 256;
constexpr uint32_t kMaxHistory = 256;  // velocity histories kept per world

constexpr uint8_t kCellFailed = 1u;    // the last op failed; waiting to retry
constexpr uint8_t kCellBlocking = 2u;  // a blocking source needs it now

constexpr uint8_t kProxyHidden = 0;
constexpr uint8_t kProxyWarming = 1;
constexpr uint8_t kProxyShown = 2;

struct CellState {
    int8_t current;  // last reported
    int8_t wanted;
    uint8_t pending;  // AGES_STREAM_OP_*
    uint8_t flags;    // kCell*
    uint32_t state_frame;
    uint32_t retry_frame;
    uint32_t issued_frame;
};

// What the last query found for a cell. Kept while unchanged frames skip the
// query, and saved with the world.
struct CellQuery {
    CellSourceInfo info;
    int8_t range;  // strongest target of a source in range
    int8_t keep;   // strongest target of a source within the hysteresis range
};

struct ProxyState {
    uint8_t state;  // kProxy*
    uint8_t retry;  // its command did not fit last frame
    WarmupState warm;
};

struct SourceRecord {
    uint64_t id;
    VelocityState velocity;
    QuantizedSource quantized;
};

struct CandidateResult {
    CellQuery query;
    uint8_t done;
};

// A (source, shape) pair ready for the exact tests, in ground coordinates.
struct PreparedShape {
    float center[3];
    float axis[3];
    SectorTest sector;
    float radius;       // fixed radius, unless grid_range
    float range_scale;  // times the grid's loading range, if grid_range
    float extra;
    uint64_t grids;  // bit i: applies to grid i
    uint32_t source;
    uint8_t grid_range;
    uint8_t is_sector;
    uint8_t force_2d;
};

struct PreparedSource {
    float velocity_cm[3];  // ground coordinates, centimetres per second
    int32_t priority;
    int32_t target;
    uint8_t block_on_slow;
    uint8_t velocity_sort;
};

// A cell op waiting for a budget.
struct CellOp {
    CellSortKey key;
    uint32_t op;
    uint8_t retry;
};

struct World {
    Host host;
    const Space* space = nullptr;
    Layout* layout = nullptr;
    uint64_t id = 0;
    ages_stream_config config = {};

    uint64_t frame = 0;  // number of update_end calls
    uint64_t query_hash = 0;
    uint32_t has_query_hash = 0;
    uint32_t layer_epoch = 0;
    uint32_t config_epoch = 0;

    Array<CellState> cells;
    Array<CellQuery> query;
    Array<ProxyState> proxies;
    Array<int8_t> layer_requested;
    Array<int8_t> layer_effective;
    Array<SourceRecord> history;
    bool layers_dirty = true;

    // Derived from the state above (rebuilt after a load), so that a frame only
    // visits cells and proxies that can change.
    BitSet queried;    // cells with query results
    BitSet live;       // not Unloaded, or an op or retry outstanding
    BitSet dirty;      // inputs changed since the last update_end
    BitSet unsettled;  // wanted differs from current, or an op or retry outstanding
    BitSet warming;    // proxies warming up
    BitSet proxy_retry;
    uint32_t count_wanted = 0;
    uint32_t count_loaded = 0;
    uint32_t count_activated = 0;
    uint32_t count_loading = 0;  // pending loads that count against the budget
    uint32_t count_pending_loads = 0;
    uint32_t count_shown = 0;
    bool full_refresh = true;

    // Frame.
    bool in_update = false;
    bool querying = false;
    ages_stream_frame frame_info = {};
    Array<ages_stream_source> sources;
    Array<ages_stream_shape> shapes;
    Array<ages_vec3> velocities;
    Array<PreparedShape> prepared;
    Array<PreparedSource> prepared_sources;
    BitSet candidate_set;
    Array<uint32_t> candidates;
    Array<CandidateResult> results;
    BitSet proxy_check;
    Array<CellOp> ops_hide, ops_activate, ops_load;
    ages_stream_frame_result last_result = {};

    bool init(Host h, const Space* s, Layout* l);
    void rebuild_derived();

    bool always_loaded(uint32_t c) const { return (layout->geom[c].flags & AGES_STREAM_CELL_ALWAYS_LOADED) != 0; }

    // Every change of current / wanted / pending / flags goes through these, so
    // the counters and sets stay right.
    void refresh_cell(uint32_t c)
    {
        CellState& s = cells[c];
        const bool failed = (s.flags & kCellFailed) != 0;
        live.assign(c, s.current > 0 || s.pending != 0 || failed);
        const bool open = s.wanted != s.current || s.pending != 0 || failed;
        unsettled.assign(c, open);
        if (!open) s.flags &= uint8_t(~kCellBlocking);
    }
    void set_current(uint32_t c, int8_t v)
    {
        CellState& s = cells[c];
        count_loaded += uint32_t(v > 0) - uint32_t(s.current > 0);
        count_activated += uint32_t(v == AGES_STREAM_ACTIVATED) - uint32_t(s.current == AGES_STREAM_ACTIVATED);
        s.current = v;
    }
    void set_wanted(uint32_t c, int8_t v)
    {
        CellState& s = cells[c];
        count_wanted += uint32_t(v > 0) - uint32_t(s.wanted > 0);
        s.wanted = v;
    }
    void set_pending(uint32_t c, uint8_t op)
    {
        CellState& s = cells[c];
        const uint32_t was = s.pending == AGES_STREAM_OP_LOAD, is = op == AGES_STREAM_OP_LOAD;
        count_pending_loads += is - was;
        if (!always_loaded(c)) count_loading += is - was;
        s.pending = op;
    }
    void set_proxy(uint32_t p, uint8_t state)
    {
        ProxyState& s = proxies[p];
        count_shown += uint32_t(state == kProxyShown) - uint32_t(s.state == kProxyShown);
        s.state = state;
        warming.assign(p, state == kProxyWarming);
    }

    // The state the cell's layers allow.
    int32_t layer_state(uint32_t c) const;
    void resolve_layers();
};

// world.cpp
void default_config(ages_stream_config* out);
ages_result check_config(const ages_stream_config* in);
ages_result world_report(World* w, ages_cview reports);
ages_result world_set_layers(World* w, ages_cview states);
void world_read_cell(const World& w, uint32_t c, ages_stream_cell_runtime* out);
void world_fill_info(const World& w, ages_stream_world_info* out);

// update.cpp
ages_result world_update_begin(World* w, const ages_stream_frame* frame, ages_cview sources, ages_cview shapes,
                               uint32_t* out_job_count);
ages_result world_update_range(World* w, uint32_t begin, uint32_t end);
ages_result world_update_end(World* w, ages_view commands, ages_stream_frame_result* out);

}  // namespace stream
}  // namespace ages

#endif
