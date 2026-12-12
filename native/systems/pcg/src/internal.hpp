// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The runtime's own objects. Everything here is touched only in MAIN calls,
// except the parts of a Task that its work items write (exec.cpp).
#ifndef AGES_PCG_INTERNAL_HPP
#define AGES_PCG_INTERNAL_HPP

#include "ages/ages_pcg_nodes.h"
#include "ages/core/handle_pool.hpp"
#include "ages/core/hash_map.hpp"
#include "src/spawn.hpp"
#include "src/strings.hpp"

namespace ages {
namespace pcg {

constexpr const char* kSystem = "pcg";

// Grid levels order from fine to coarse by "rank": the grid size in metres, with
// unbounded above every size. CNode::grid is 0 when no GRID_SIZE node applies.
constexpr uint32_t kGridCoarsest = 0xFFFFFFFFu;
constexpr uint32_t kMaxLevels = AGES_PCG_MAX_GRID_LEVELS + 1;  // a generator may add its own default
inline uint32_t grid_rank(uint32_t grid_m) { return grid_m ? grid_m : kGridCoarsest; }
inline uint32_t rank_grid(uint32_t rank) { return rank == kGridCoarsest ? AGES_PCG_GRID_UNBOUNDED : rank; }

// ---- compiled graphs (compile.cpp) ------------------------------------------------
struct CInput {  // one incoming edge
    uint32_t node;  // compiled node index (always earlier in the node array)
    uint32_t pin;   // its OUT pin index
};
struct CPin {  // one IN pin
    uint32_t label;
    uint32_t data_mask;
    uint32_t flags;
    uint32_t first_edge;
    uint32_t edge_count;
};
struct COverride {
    uint32_t field;
    uint32_t first_edge;
    uint32_t edge_count;
};
struct CNode {
    const NodeKind* kind;  // into the registry; null = unknown kind (culled)
    uint32_t kind_id;
    uint32_t report_node;  // index in the registered blob (inlined: the subgraph node)
    uint64_t node_key;     // stable across waves; part of batch ids
    uint32_t blob;         // which blob its strings and settings arrays come from
    uint32_t settings_at;  // into CompiledGraph::settings
    uint32_t settings_size;
    int32_t seed;          // the node's own seed
    uint32_t flags;        // AGES_PCG_NODEF_*
    uint32_t in_first;
    uint32_t in_count;
    uint32_t out_count;
    uint32_t override_first;
    uint32_t override_count;
    uint64_t static_inactive;  // OUT pins that never carry data
    uint32_t culled;           // never runs
    uint32_t grid;             // rank set by GRID_SIZE ancestors, 0 = the generator's grid
    uint32_t out_label_first;  // dynamic subgraph nodes: their OUT pin labels in CompiledGraph::labels
    uint32_t _pad;
};
// A node that runs. A SUBGRAPH node that is still there and runnable is dynamic
// (static ones are inlined away, or culled when they cannot be).
inline bool node_runs(const CNode& n) { return !n.culled && (n.kind || n.kind_id == AGES_PCG_NODE_SUBGRAPH); }
struct SourceFilter {  // one "get sources" node
    uint32_t kind_mask;
    uint32_t tag_mode;
    uint32_t tag_count;
    uint32_t tags[AGES_PCG_MAX_SOURCE_TAGS];
};
struct BlobCopy {
    uint8_t* data;
    uint64_t size;
};
struct CompiledGraph {
    ages::Host host;
    uint32_t refs = 1;  // the asset and each running cell
    ages::Array<BlobCopy> blobs;  // [0] is the registered blob
    ages::Array<CNode> nodes;     // topological order
    ages::Array<CPin> pins;
    ages::Array<CInput> edges;
    ages::Array<COverride> overrides;
    ages::Array<uint8_t> settings;  // full-size settings structs, 8-aligned
    ages::Array<SourceFilter> filters;
    ages::Array<uint64_t> subgraphs;  // asset ids referenced, present or not
    // How this graph is run as a dynamic subgraph.
    ages::Array<CPin> results;     // the OUTPUT node's pins and their sources
    ages::Array<uint32_t> labels;  // pin labels
    uint32_t input_node = AGES_PCG_NONE;  // compiled index of INPUT
    uint32_t input_label_first = 0;       // INPUT's OUT pins, in `labels`
    uint32_t input_label_count = 0;
    ages::Array<ages_pcg_grid_radius> radii;
    float margin = 0.0f;
    uint32_t default_grid_m = 0;
    uint32_t grid_count = 1;
    uint32_t multi_grid = 0;  // some node's level comes from a GRID_SIZE node
    uint32_t node_count = 0;  // nodes of blob 0
    uint32_t task_count = 0;  // nodes that can run
    uint64_t content_crc = 0;

    explicit CompiledGraph(ages::Host h)
        : host(h), blobs(h), nodes(h), pins(h), edges(h), overrides(h), settings(h), filters(h), subgraphs(h),
          results(h), labels(h), radii(h)
    {
    }
    ~CompiledGraph()
    {
        for (const BlobCopy& b : blobs) host.free(b.data);
    }
    const ages_pcg_graph_header* header(uint32_t blob = 0) const
    {
        return reinterpret_cast<const ages_pcg_graph_header*>(blobs[blob].data);
    }
};
inline void graph_release(CompiledGraph* g)
{
    if (g && --g->refs == 0) {
        const ages::Host host = g->host;
        host.destroy(g);
    }
}

// The sections of a checked blob.
struct BlobView {
    const ages_pcg_graph_header* h;
    const ages_pcg_node_def* nodes;
    const ages_pcg_pin_def* pins;
    const ages_pcg_edge_def* edges;
    const ages_pcg_param_def* params;
    const ages_pcg_grid_radius* radii;
    const uint8_t* settings;
    const char* strings;
};
inline BlobView blob_view(const uint8_t* blob)
{
    BlobView v;
    v.h = reinterpret_cast<const ages_pcg_graph_header*>(blob);
    uint64_t at = sizeof(ages_pcg_graph_header);
    const auto section = [&](uint64_t bytes) {
        at = (at + 7) & ~uint64_t(7);
        const uint8_t* p = blob + at;
        at += bytes;
        return p;
    };
    v.nodes = reinterpret_cast<const ages_pcg_node_def*>(section(uint64_t(v.h->node_count) * sizeof(ages_pcg_node_def)));
    v.pins = reinterpret_cast<const ages_pcg_pin_def*>(section(uint64_t(v.h->pin_count) * sizeof(ages_pcg_pin_def)));
    v.edges = reinterpret_cast<const ages_pcg_edge_def*>(section(uint64_t(v.h->edge_count) * sizeof(ages_pcg_edge_def)));
    v.params = reinterpret_cast<const ages_pcg_param_def*>(section(uint64_t(v.h->param_count) * sizeof(ages_pcg_param_def)));
    v.radii = reinterpret_cast<const ages_pcg_grid_radius*>(section(uint64_t(v.h->radius_count) * sizeof(ages_pcg_grid_radius)));
    v.settings = section(v.h->settings_size);
    v.strings = reinterpret_cast<const char*>(section(v.h->strings_size));
    return v;
}

struct Asset {
    uint64_t id;
    BlobCopy blob;
    CompiledGraph* graph;  // never null
    ages::Array<ages_pcg_diag> diags;
    uint32_t errors = 0;
    uint32_t warnings = 0;

    explicit Asset(ages::Host h) : id(0), blob{nullptr, 0}, graph(nullptr), diags(h) {}
};

// ---- sources ------------------------------------------------------------------------
struct Source {
    uint64_t id;
    uint64_t revision;
    int32_t kind;
    TagList tags;
    ages_pcg_dtransform transform;
    dbox bounds;
    Data* data;  // null between state_load and the host's re-registration
    uint32_t tile_cols = 0;  // heightfields: 64x64 sample tiles
    uint32_t tile_rows = 0;
    uint64_t layout = 0;     // sample counts, spacing and scale
    float height_min = 0.0f;  // local, after height_scale
    float height_max = 0.0f;
    ages::Array<uint64_t> tiles;

    explicit Source(ages::Host h)
        : id(0), revision(0), kind(0), tags(), transform(), bounds(empty_box()), data(nullptr), tiles(h)
    {
    }
};

// ---- cells ----------------------------------------------------------------------------
enum class CellState : uint8_t {
    Pending,    // known, never generated (a REFRESH starts it)
    Queued,
    Running,
    Generated,
};
struct BatchRec {  // a published batch
    uint64_t id;
    uint64_t generator;
    ages_pcg_cell_key cell;
    uint32_t node_index;
    uint32_t _pad;
    uint64_t content_hash;
    SpawnBlock* block;
};
struct InspectItem {
    uint32_t node_index;
    uint32_t pin_label;
    Data* data;
};
// What a cell keeps for the finer cells that read it (levels.cpp).
struct ExportNode {
    uint32_t node;
    uint32_t _pad;
    uint64_t inactive_mask;
};
struct ExportData {
    uint32_t node;
    uint32_t pin;
    Data* data;  // holds a reference
};
struct CellRun;
struct Cell {
    ages_pcg_cell_key key;
    CellState state = CellState::Queued;
    uint8_t dirty = 0;
    uint8_t bypass_cache = 0;
    uint8_t stale = 0;  // generated by an earlier library image (not saved)
    uint8_t has_output = 0;  // generated at least once and not cleaned since
    uint8_t exports_ready = 0;  // export_nodes and exports are current (not saved)
    float priority = 0.0f;
    uint64_t export_hash = 0;  // of the last published exports, 0 = none yet
    ages::Array<ExportNode> export_nodes;
    ages::Array<ExportData> exports;
    ages::Array<BatchRec*> batches;
    ages::Array<InspectItem> inspect;
    CellRun* run = nullptr;

    explicit Cell(ages::Host h) : key(), export_nodes(h), exports(h), batches(h), inspect(h) {}
};

struct World;
struct ParamStore {  // a graph parameter override of a generator
    uint32_t name_id;
    int32_t type;
    uint32_t at;  // into Generator::param_bytes, 8-aligned
    uint32_t size;
};
struct Generator {
    uint64_t handle = 0;
    World* world = nullptr;
    ages_pcg_generator_desc desc = {};  // params pointer unused
    ages::Array<ParamStore> params;
    ages::Array<uint8_t> param_bytes;
    ages::Array<Cell*> cells;  // sorted by key
    ages::Array<uint32_t> inspect_nodes;
    ages::Array<ages_pcg_node_stat> stats;
    uint8_t full_request = 0;  // a GENERATE for everything is in effect
    uint8_t had_work = 0;
    uint32_t error_count = 0;
    uint64_t last_generation_ns = 0;
    uint64_t started_ns = 0;

    explicit Generator(ages::Host h) : params(h), param_bytes(h), cells(h), inspect_nodes(h), stats(h) {}
};

// ---- tasks and waves -----------------------------------------------------------------
enum class TaskStatus : uint8_t { Waiting, Ready, WaitingHost, Child, Done, Culled, Failed };
enum class Phase : uint8_t { Prepare, Slices, Finish, Complete };
struct Task {
    CellRun* run;
    uint32_t node;
    TaskStatus status = TaskStatus::Waiting;
    Phase phase = Phase::Prepare;
    uint32_t slice_next = 0;   // slices handed to waves so far
    uint32_t slices_done = 0;  // atomic
    uint32_t want_queries = 0;  // atomic: a step of the phase returned NeedQueries
    uint32_t failed = 0;        // atomic: a step returned Error
    uint32_t queries_sent = 0;
    uint32_t unanswered = 0;
    uint32_t in_wave = 0;
    uint32_t external = 0;  // not this cell's level: filled from a coarser cell, or unused
    CellRun* child = nullptr;  // dynamic subgraph: its run, kept until this run is freed
    uint64_t key = 0;
    uint64_t ns = 0;  // atomic
    uint64_t inactive_mask = 0;
    ages::Array<uint8_t> settings;  // after overrides
    Strings strings;
    ages::Array<Data*> input_items;
    ages::Array<InputPin> inputs;
    OutputSink out;
    QuerySink queries;
    SpawnSink spawn;
    DiagSink diag;
    ages::Array<Published> outputs;  // committed; each holds a reference
    TaskCtx ctx;

    Task(ages::Host h, CellRun* r, uint32_t n)
        : run(r), node(n), settings(h), input_items(h), inputs(h), spawn{h, ages::Array<SpawnBlock*>(h)},
          outputs(h), ctx()
    {
        queries.init(h);
        diag.list.init(h);
    }
};
struct CellRun {
    Generator* gen;
    Cell* cell;  // null once cancelled
    CompiledGraph* graph;
    ages::Host host;  // copy that TaskCtx::host points to
    CellInfo info = {};
    ages::Array<SourceRef> sources;  // each holds a reference
    ages::Array<ParamValue> params;
    ages::Array<uint8_t> param_bytes;
    ages::Array<uint32_t> ranks;  // each node's grid level in this generator
    Task* tasks = nullptr;
    uint32_t task_count = 0;
    uint32_t remaining = 0;
    uint32_t errors = 0;
    uint32_t cancelled = 0;  // on the root run
    // Dynamic subgraphs: a run inside a task of another run.
    CellRun* root;
    Task* parent = nullptr;
    uint64_t key_seed = 0;      // keeps node keys of different instances apart
    uint32_t report_node = 0;   // the outermost subgraph node, for events and stats
    uint32_t depth = 0;
    uint32_t total_tasks = 0;   // on the root run: tasks of every run in this cell

    CellRun(ages::Host h, Generator* g, Cell* c, CompiledGraph* gr)
        : gen(g), cell(c), graph(gr), host(h), sources(h), params(h), param_bytes(h), ranks(h), root(this)
    {
        ++gr->refs;
    }
};
struct WaveItem {
    Task* task;
    Phase phase;
    uint32_t slice;
};
struct PendingQuery {
    uint64_t id;
    Task* task;
    uint32_t index;
    uint32_t fetched;
};

// ---- result cache (cache.cpp) -----------------------------------------------------------
struct CacheEntry {
    uint64_t key;
    CacheEntry* prev;
    CacheEntry* next;
    uint64_t bytes;
    uint64_t inactive_mask;
    ages::Array<Published> outputs;
    ages::Array<SpawnBlock*> spawns;

    explicit CacheEntry(ages::Host h) : key(0), prev(nullptr), next(nullptr), bytes(0), inactive_mask(0), outputs(h), spawns(h) {}
};
struct Cache {
    ages::Host host;
    ages::Array<CacheEntry*> entries;  // sorted by key
    CacheEntry* head = nullptr;        // most recently used
    CacheEntry* tail = nullptr;
    uint64_t bytes = 0;
    uint64_t budget = 0;

    explicit Cache(ages::Host h) : host(h), entries(h) {}
    ~Cache() { clear(); }
    CacheEntry* find(uint64_t key);  // moves it to the front
    // Takes references to the outputs and spawn blocks, then evicts over budget.
    void store(uint64_t key, const ages::Array<Published>& outputs, uint64_t inactive_mask,
               const ages::Array<SpawnBlock*>& spawns);
    void clear();

private:
    uint32_t lower_bound(uint64_t key) const;
    void unlink(CacheEntry* e);
    void push_front(CacheEntry* e);
    void remove(CacheEntry* e);
};

// ---- world and context --------------------------------------------------------------
struct World {
    ages::Host host;
    uint64_t handle = 0;
    ages_pcg_world_desc desc = {};
    ages_space space = {};
    double seed_quantum = 0.01;
    StringTable strings;
    ages::Array<Source*> sources;  // sorted by id
    ages::Array<ages_pcg_gen_source> gen_sources;
    ages::Array<Generator*> generators;  // in handle index order
    ages::Array<ages_pcg_event> events;
    uint32_t events_sorted = 0;  // in drain order; cleared by a new event
    ages::Array<BatchRec*> batches;  // sorted by id
    Cache cache;
    // executor
    ages::Array<WaveItem> wave;
    ages::Array<CellRun*> graveyard;  // cancelled while a wave was open
    ages::Array<Scratch*> scratch;    // one per worker
    ages::Array<PendingQuery> queries;  // sorted by id
    uint64_t next_query = 0;
    uint32_t wave_open = 0;
    uint32_t wave_done = 0;  // atomic
    ages_pcg_exec_stats stats = {};  // not yet reported by exec_end
    uint32_t warned_missing_data = 0;

    explicit World(ages::Host h)
        : host(h), strings(h), sources(h), gen_sources(h), generators(h), events(h), batches(h), cache(h), wave(h),
          graveyard(h), scratch(h), queries(h)
    {
    }
};

}  // namespace pcg
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::pcg::NodeRegistry nodes;
    ages::pcg::DataRegistry data = {};
    ages::Array<ages::pcg::Asset*> assets;  // sorted by id
    ages::HandlePool world_pool;
    ages::Array<ages::pcg::World*> worlds;  // by slot index
    ages::HandlePool gen_pool;
    ages::Array<ages::pcg::Generator*> generators;  // by slot index
    ages::pcg::StringTable names;

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), assets(h), world_pool(h, AGES_PCG_MAX_WORLDS), worlds(h), gen_pool(h), generators(h), names(h)
    {
    }
};

namespace ages {
namespace pcg {

// ---- compile.cpp / blob_reader.cpp ---------------------------------------------------
// Structural validation of an untrusted blob (8-aligned copy).
ages_result blob_check(const uint8_t* blob, uint64_t size);
// Compile a checked blob. Node problems go to `diags`; the result is null only on
// out of memory.
CompiledGraph* compile_graph(ages_plugin_ctx* ctx, uint64_t asset_id, const BlobCopy& blob,
                             ages::Array<ages_pcg_diag>* diags);
uint32_t attr_size(int32_t type);  // output-layout bytes of AGES_PCG_ATTR_*, 0 = unknown

// ---- assets.cpp -----------------------------------------------------------------------
Asset* find_asset(ages_plugin_ctx* ctx, uint64_t id);
ages_result asset_register(ages_plugin_ctx* ctx, uint64_t id, ages_cview blob, ages_pcg_asset_info* out);
ages_result asset_unregister(ages_plugin_ctx* ctx, uint64_t id);
void asset_free_all(ages_plugin_ctx* ctx);

// ---- world.cpp / sources.cpp -----------------------------------------------------------
World* find_world(ages_plugin_ctx* ctx, ages_pcg_world h);
ages_result world_create(ages_plugin_ctx* ctx, const ages_pcg_world_desc* desc, ages_pcg_world* out);
ages_result world_destroy(ages_plugin_ctx* ctx, ages_pcg_world h);
void world_free(ages_plugin_ctx* ctx, World* w);
World* world_new(ages_plugin_ctx* ctx, const ages_pcg_world_desc& desc);
Source* find_source(World* w, uint64_t id);
ages_result source_set(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_source_desc* desc);
ages_result source_remove(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id);
void source_free(World* w, Source* s);

// ---- generators.cpp / cells.cpp ---------------------------------------------------------
Generator* find_generator(ages_plugin_ctx* ctx, uint64_t handle);
ages_result generator_create(ages_plugin_ctx* ctx, ages_pcg_world world, const ages_pcg_generator_desc* desc,
                             ages_pcg_generator* out);
ages_result generator_update(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_generator_desc* desc);
ages_result generator_destroy(ages_plugin_ctx* ctx, ages_pcg_generator gen);
ages_result generator_request(ages_plugin_ctx* ctx, ages_pcg_generator gen, int32_t request, const ages_pcg_dbox* bounds);
ages_result generator_info(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_generator_info* out);
void generator_free(ages_plugin_ctx* ctx, Generator* g);  // without events
// The graph this generator runs now, or null (asset missing, or disabled).
CompiledGraph* generator_graph(ages_plugin_ctx* ctx, const Generator* g);
uint32_t generator_grid(ages_plugin_ctx* ctx, const Generator* g);  // metres, 0 = unpartitioned
double grid_units(const World* w, uint32_t grid_m);                  // host units, 0 for unbounded
dbox generator_box(const Generator* g);                              // world AABB
void cell_geometry(const World* w, const Generator* g, const ages_pcg_cell_key& key, dbox* cell_box, dbox* bounds);
bool key_less(const ages_pcg_cell_key& a, const ages_pcg_cell_key& b);
Cell* find_cell(Generator* g, const ages_pcg_cell_key& key, uint32_t* at);
Cell* add_cell(World* w, Generator* g, const ages_pcg_cell_key& key);
// Remove a cell and its outputs, with BATCH_REMOVED and CELL_CLEANED events.
void clean_cell(World* w, Generator* g, uint32_t index);
void queue_cell(World* w, Generator* g, Cell* c);  // cancels a run in progress
// The grid cells overlapping `box` (and the generator). False if there are too many.
bool cells_in_box(const World* w, const Generator* g, uint32_t grid_m, const dbox& box,
                  ages::Array<ages_pcg_cell_key>* out);
// Drop cells the generator no longer covers; add missing ones as `missing`.
void sync_cells(ages_plugin_ctx* ctx, Generator* g, CellState missing);
void graph_changed(ages_plugin_ctx* ctx, uint64_t asset_id, bool removed);
// The graph and every graph it can run, directly or not. False: out of memory.
bool graph_closure(ages_plugin_ctx* ctx, const CompiledGraph* graph, ages::Array<const CompiledGraph*>* out,
                   uint64_t find, bool* found);
// Mark the cells that read a source of this kind and tags and overlap `box`.
void dirty_cells(ages_plugin_ctx* ctx, World* w, int32_t source_kind, const TagList& tags, const dbox& box);
uint32_t source_data_mask(int32_t source_kind);

// ---- levels.cpp: hierarchical grids -------------------------------------------------
// The level each compiled node runs at, given the generator's own grid.
bool node_ranks(const CompiledGraph* graph, uint32_t default_rank, ages::Array<uint32_t>* out);
// The levels of one generator, in cell-key order (unbounded first, then finest to
// coarsest), and which of them the cells of each level read from.
struct LevelPlan {
    uint32_t count;
    uint32_t grid[kMaxLevels];
    uint32_t reads[kMaxLevels];  // bit j: level i reads level j
};
bool level_plan(ages_plugin_ctx* ctx, const Generator* g, LevelPlan* out);  // false: out of memory
uint32_t level_index(const LevelPlan& plan, uint32_t grid_m);  // count when not a level
// The cells of every level that overlap `box`, sorted. False if there are too many.
bool level_cells(ages_plugin_ctx* ctx, const Generator* g, const LevelPlan& plan, const dbox& box,
                 ages::Array<ages_pcg_cell_key>* out);
ages_pcg_cell_key ancestor_key(const ages_pcg_cell_key& key, uint32_t grid_m);  // grid_m coarser than the key's
// Queue the coarser cells that queued cells still wait for.
void queue_ancestors(ages_plugin_ctx* ctx, World* w);
bool ancestors_ready(Generator* g, const LevelPlan& plan, const Cell* c);
// After a cell finished: keep what finer cells read, re-queue them if it changed.
void publish_exports(ages_plugin_ctx* ctx, World* w, CellRun* run);
void drop_exports(World* w, Cell* c);

// ---- scheduler.cpp ------------------------------------------------------------------
void schedule_runtime(ages_plugin_ctx* ctx, World* w);
ages_result gen_sources_set(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_gen_source* sources, uint32_t count);

// ---- exec.cpp / tasks.cpp -----------------------------------------------------------
ages_result exec_begin(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_exec_params* params,
                       ages_pcg_exec_plan* out);
ages_result exec_run_range(ages_plugin_ctx* ctx, ages_pcg_world h, uint32_t begin, uint32_t end, uint32_t worker);
ages_result exec_end(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_exec_stats* out);
ages_result exec_run_blocking(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t budget_ns, int32_t* out_status);
void cancel_run(World* w, Cell* c);  // no-op when the cell is not running
void run_free(World* w, CellRun* run);
void free_scratch(World* w);
CellRun* run_start(ages_plugin_ctx* ctx, World* w, Generator* g, Cell* c, CompiledGraph* graph);
// Advance every task of a run as far as it can go without a wave: dynamic
// culling and cache hits. Returns true when the whole run is finished.
bool run_progress(ages_plugin_ctx* ctx, World* w, CellRun* run);
void task_commit(ages_plugin_ctx* ctx, World* w, Task* t);
void task_discard(World* w, Task* t);
void task_start_phase(Task* t);  // after the previous phase finished
void register_task_queries(World* w, Task* t);

// ---- queries.cpp ----------------------------------------------------------------------
ages_result queries_fetch(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_query* out, uint32_t capacity, uint32_t* count);
ages_result queries_submit(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_query_result* results, uint32_t count);

// ---- outputs.cpp ------------------------------------------------------------------------
void push_event(World* w, const Generator* g, int32_t kind, const ages_pcg_cell_key& cell, uint64_t batch_id,
                uint32_t node_index, int32_t code);
void commit_cell(World* w, CellRun* run);  // diff batches, queue events, mark generated
void drop_batch(World* w, BatchRec* b);    // remove from the world table and free
BatchRec* find_batch(World* w, uint64_t id, uint32_t* at);
ages_result events_drain(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_event* out, uint32_t capacity, uint32_t* count);
ages_result batch_info(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id, ages_pcg_batch_info* out);
ages_result batch_read(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t id, uint32_t first, const ages_pcg_dvec3* origin,
                       ages_view transforms, ages_view custom, ages_view seeds, uint32_t* count);
void update_idle(ages_plugin_ctx* ctx, World* w);

// ---- inspect.cpp ------------------------------------------------------------------------
ages_result inspect_set(ages_plugin_ctx* ctx, ages_pcg_generator gen, uint32_t node_index, uint32_t enable);
ages_result inspect_data(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell, uint32_t node_index,
                         ages_pcg_data_info* out, uint32_t capacity, uint32_t* count);
ages_result inspect_attributes(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                               uint32_t node_index, uint32_t data_index, ages_pcg_attr_info* out, uint32_t capacity,
                               uint32_t* count);
ages_result inspect_points(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                           uint32_t node_index, uint32_t data_index, uint64_t first, ages_view out, uint64_t* count);
ages_result inspect_values(ages_plugin_ctx* ctx, ages_pcg_generator gen, const ages_pcg_cell_key* cell,
                           uint32_t node_index, uint32_t data_index, uint32_t name_id, uint64_t first, ages_view out,
                           uint64_t* count);
ages_result node_stats(ages_plugin_ctx* ctx, ages_pcg_generator gen, ages_pcg_node_stat* out, uint32_t capacity,
                       uint32_t* count);
void inspect_drop(World* w, Cell* c, uint32_t node_index);  // AGES_PCG_NONE = all

// ---- state.cpp ------------------------------------------------------------------------
void state_clear(ages_plugin_ctx* ctx);  // destroy every world; assets stay
ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size);

}  // namespace pcg
}  // namespace ages

#endif
