// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The wave executor (DESIGN.md section 7): exec_begin picks the work, any number
// of exec_run_range calls run it, exec_end merges the results in item order.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

constexpr uint32_t kMaxWorkers = 4096;

struct Candidate {
    float priority;
    uint32_t gen;  // position in World::generators
    Generator* g;
    Cell* c;
};

// Cells in `state`, in execution order. Queued cells that cannot start are left out.
void ordered_cells(ages_plugin_ctx* ctx, World* w, CellState state, ages::Array<Candidate>* out)
{
    out->clear();
    for (uint32_t i = 0; i < w->generators.size(); ++i) {
        Generator* g = w->generators[i];
        if (state == CellState::Queued && !generator_graph(ctx, g)) continue;
        for (Cell* c : g->cells)
            if (c->state == state) out->push(Candidate{c->priority, i, g, c});
    }
    sort_items(out->data(), out->size(), [](const Candidate& a, const Candidate& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        if (a.gen != b.gen) return a.gen < b.gen;
        return key_less(a.c->key, b.c->key);
    });
}

// After a state load the sources have no content until the host sets them again.
bool sources_missing(World* w)
{
    for (const Source* s : w->sources) {
        if (s->data) continue;
        if (!w->warned_missing_data)
            w->host.logf(AGES_LOG_WARN, kSystem, "generation waits: source %llu has not been set again",
                         static_cast<unsigned long long>(s->id));
        w->warned_missing_data = 1;
        return true;
    }
    w->warned_missing_data = 0;
    return false;
}

// Cells the library refreshes by itself.
void queue_automatic(ages_plugin_ctx* ctx, World* w)
{
    for (Generator* g : w->generators) {
        const uint32_t flags = g->desc.flags;
        if (!(flags & (AGES_PCG_GEN_RUNTIME | AGES_PCG_GEN_ON_CREATE)) || !generator_graph(ctx, g)) continue;
        for (Cell* c : g->cells) {
            if (c->state != CellState::Generated) continue;
            if (c->stale || ((flags & AGES_PCG_GEN_RUNTIME) && c->dirty)) queue_cell(w, g, c);
        }
    }
}

void finish_run(ages_plugin_ctx* ctx, World* w, CellRun* run)
{
    Cell* c = run->cell;
    commit_cell(w, run);
    publish_exports(ctx, w, run);
    c->run = nullptr;
    run_free(w, run);
}

// Cache hits and culling for every cell in flight; finished cells are committed.
void progress_all(ages_plugin_ctx* ctx, World* w)
{
    ages::Array<Candidate> running(w->host);
    ordered_cells(ctx, w, CellState::Running, &running);
    for (const Candidate& r : running)
        if (r.c->run && run_progress(ctx, w, r.c->run)) finish_run(ctx, w, r.c->run);
}

void add_items(World* w, Task* t, uint32_t max_items)
{
    if (t->phase == Phase::Slices) {
        while (t->slice_next < t->ctx.slice_count && w->wave.size() < max_items) {
            if (!w->wave.push(WaveItem{t, t->phase, t->slice_next})) return;
            ++t->slice_next;
            t->in_wave = 1;
        }
    } else if (w->wave.size() < max_items && w->wave.push(WaveItem{t, t->phase, 0})) {
        t->in_wave = 1;
    }
}

// The ready tasks of a run, in node order; a subgraph's tasks come where its node is.
void add_ready(World* w, CellRun* run, uint32_t max_items)
{
    for (uint32_t i = 0; i < run->task_count && w->wave.size() < max_items; ++i) {
        Task& t = run->tasks[i];
        if (t.status == TaskStatus::Ready) add_items(w, &t, max_items);
        else if (t.status == TaskStatus::Child) add_ready(w, t.child, max_items);
    }
}

bool unreported(const ages_pcg_exec_stats& s)
{
    return s.tasks_run || s.tasks_cached || s.tasks_culled || s.cells_completed || s.cells_cleaned;
}

// What a finished phase leads to.
void merge_task(ages_plugin_ctx* ctx, World* w, Task* t)
{
    const NodeKind* k = t->run->graph->nodes[t->node].kind;
    const bool failed = __atomic_load_n(&t->failed, __ATOMIC_ACQUIRE) != 0;
    if (t->phase == Phase::Slices && !failed && __atomic_load_n(&t->slices_done, __ATOMIC_ACQUIRE) < t->ctx.slice_count)
        return;  // the rest goes into a later wave
    if (failed) {
        task_commit(ctx, w, t);
        return;
    }
    if (__atomic_load_n(&t->want_queries, __ATOMIC_ACQUIRE)) {
        const uint32_t before = t->unanswered;
        register_task_queries(w, t);
        if (t->phase == Phase::Finish) {
            // finish runs again, once there is something new to look at.
            if (t->unanswered == before) {
                w->host.logf(AGES_LOG_ERROR, kSystem, "%s: asked to wait without new queries", k->name);
                t->failed = 1;
                task_commit(ctx, w, t);
                return;
            }
            t->want_queries = 0;
        } else if (t->phase == Phase::Slices && !k->finish) {
            w->host.logf(AGES_LOG_ERROR, kSystem, "%s: slices asked for queries and there is no finish", k->name);
            t->failed = 1;
            task_commit(ctx, w, t);
            return;
        } else {
            task_start_phase(t);
        }
        if (t->unanswered) t->status = TaskStatus::WaitingHost;
        else if (t->phase == Phase::Complete) task_commit(ctx, w, t);
        return;
    }
    task_start_phase(t);
    if (t->phase == Phase::Complete) task_commit(ctx, w, t);
}

struct BlockingJob {
    ages_plugin_ctx* ctx;
    ages_pcg_world world;
};

void AGES_CALL blocking_range(void* user, uint32_t begin, uint32_t end, uint32_t worker)
{
    const BlockingJob* job = static_cast<const BlockingJob*>(user);
    exec_run_range(job->ctx, job->world, begin, end, worker);
}

}  // namespace

void free_scratch(World* w)
{
    for (Scratch* s : w->scratch) w->host.destroy(s);
    w->scratch.clear();
}

ages_result exec_begin(ages_plugin_ctx* ctx, ages_pcg_world h, const ages_pcg_exec_params* params,
                       ages_pcg_exec_plan* out)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!params || params->size < sizeof *params || !out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    if (params->version != AGES_PCG_EXEC_PARAMS_VERSION) return AGES_ERR_VERSION;
    if ((params->flags & ~AGES_PCG_EXEC_NO_SCHEDULER) || params->worker_count > kMaxWorkers)
        return AGES_ERR_INVALID_ARG;
    if (w->wave_open) return AGES_ERR_STATE;

    const uint32_t workers = params->worker_count ? params->worker_count : 1;
    while (w->scratch.size() < workers) {
        Scratch* s = w->host.create<Scratch>();
        if (!s) return AGES_ERR_OUT_OF_MEMORY;
        s->init(w->host);
        if (!w->scratch.push(s)) {
            w->host.destroy(s);
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    if (!(params->flags & AGES_PCG_EXEC_NO_SCHEDULER)) {
        schedule_runtime(ctx, w);
        queue_automatic(ctx, w);
    }
    queue_ancestors(ctx, w);

    const bool held = sources_missing(w);
    uint32_t startable = 0;
    if (!held) {
        ages::Array<Candidate> queued(w->host);
        ordered_cells(ctx, w, CellState::Queued, &queued);
        uint32_t started = 0;
        const Generator* planned = nullptr;
        LevelPlan plan = {};
        for (const Candidate& q : queued) {
            if (planned != q.g) {
                if (!level_plan(ctx, q.g, &plan)) return AGES_ERR_OUT_OF_MEMORY;
                planned = q.g;
            }
            if (plan.count > 1 && !ancestors_ready(q.g, plan, q.c)) continue;  // its coarser cells go first
            if (params->max_new_cells && started == params->max_new_cells) {
                ++startable;
                continue;
            }
            if (!run_start(ctx, w, q.g, q.c, generator_graph(ctx, q.g))) return AGES_ERR_OUT_OF_MEMORY;
            ++started;
        }
    }

    // Build the wave: ready tasks of the cells in flight, most urgent cell first.
    // Finish what needs no wave first: finishing a coarse cell can cancel the
    // finer cells that read it, which must not have work in the wave.
    progress_all(ctx, w);
    w->wave.clear();
    w->wave_done = 0;
    const uint32_t max_items = params->max_work_items ? params->max_work_items : AGES_PCG_DEFAULT_WAVE_ITEMS;
    ages::Array<Candidate> running(w->host);
    ordered_cells(ctx, w, CellState::Running, &running);
    for (const Candidate& r : running) {
        CellRun* run = r.c->run;
        if (!run) continue;
        add_ready(w, run, max_items);
    }
    update_idle(ctx, w);

    ages_pcg_exec_plan plan = {};
    plan.size = sizeof plan;
    plan.version = AGES_PCG_EXEC_PLAN_VERSION;
    plan.work_count = w->wave.size();
    plan.pending_queries = w->queries.size();
    for (const Generator* g : w->generators) {
        for (const Cell* c : g->cells) {
            if (c->run) ++plan.active_cells;
            if (c->state == CellState::Queued) ++plan.queued_cells;
        }
    }
    // A wave with no items still has to be closed: exec_end reports what
    // exec_begin finished from the cache.
    if (plan.work_count || startable || unreported(w->stats)) {
        plan.status = AGES_PCG_STATUS_WORK;
        w->wave_open = 1;
    } else {
        plan.status = plan.pending_queries ? AGES_PCG_STATUS_WAITING_HOST : AGES_PCG_STATUS_IDLE;
    }
    *out = plan;
    return AGES_OK;
}

ages_result exec_run_range(ages_plugin_ctx* ctx, ages_pcg_world h, uint32_t begin, uint32_t end, uint32_t worker)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (!w->wave_open) return AGES_ERR_STATE;
    if (begin > end || end > w->wave.size() || worker >= w->scratch.size()) return AGES_ERR_INVALID_ARG;

    const ages_host_api* api = w->host.api();
    for (uint32_t i = begin; i < end; ++i) {
        const WaveItem& item = w->wave[i];
        Task* t = item.task;
        const CellRun* run = t->run;
        if (!run->root->cancelled) {
            const CNode& n = run->graph->nodes[t->node];
            const NodeKind* k = n.kind;
            Scratch* scratch = w->scratch[worker];
            scratch->reset();
            TaskCtx call = t->ctx;
            call.scratch = scratch;
            const bool single = item.phase != Phase::Slices || call.slice_count == 1;

            const uint64_t t0 = api->time_ns(api->user);
            Step step = Step::Done;
            if (item.phase == Phase::Prepare) step = k->prepare(call);
            else if (item.phase == Phase::Slices) step = k->run_slice(call, item.slice);
            else step = k->finish(call);

            if (single) {
                t->ctx.slice_count = call.slice_count;
                t->ctx.task_state = call.task_state;
            }
            if (step == Step::Error) __atomic_store_n(&t->failed, 1u, __ATOMIC_RELEASE);
            if (step == Step::NeedQueries) __atomic_store_n(&t->want_queries, 1u, __ATOMIC_RELEASE);

            // Content CRCs of the final outputs, off the main thread.
            const bool last = item.phase == Phase::Finish || (single && !k->finish && (item.phase == Phase::Slices ||
                                                                                       !k->run_slice));
            if (step == Step::Done && last && (k->flags & (NODE_CONTENT_CRC | NODE_NO_CACHE | NODE_HOST_QUERIES))) {
                for (const Published& p : t->out.items) {
                    Data* d = p.data;
                    if (d->crc || !d->vt->content_crc) continue;
                    d->crc = d->vt->content_crc(d);
                    if (!d->crc) d->crc = 1;
                }
            }
            __atomic_fetch_add(&t->ns, api->time_ns(api->user) - t0, __ATOMIC_RELAXED);
            if (item.phase == Phase::Slices) __atomic_fetch_add(&t->slices_done, 1u, __ATOMIC_RELEASE);
        }
        __atomic_fetch_add(&w->wave_done, 1u, __ATOMIC_RELEASE);
    }
    return AGES_OK;
}

ages_result exec_end(ages_plugin_ctx* ctx, ages_pcg_world h, ages_pcg_exec_stats* out)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    if (out && out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    if (!w->wave_open || __atomic_load_n(&w->wave_done, __ATOMIC_ACQUIRE) != w->wave.size()) return AGES_ERR_STATE;

    for (const WaveItem& item : w->wave) {
        Task* t = item.task;
        if (!t->in_wave) continue;  // already merged (several slices)
        t->in_wave = 0;
        if (!t->run->root->cancelled) merge_task(ctx, w, t);
    }
    w->wave.clear();
    w->wave_open = 0;
    for (CellRun* run : w->graveyard) run_free(w, run);
    w->graveyard.clear();

    progress_all(ctx, w);
    update_idle(ctx, w);

    if (out) {
        *out = w->stats;
        out->size = sizeof *out;
        out->version = AGES_PCG_EXEC_STATS_VERSION;
        out->events_pending = w->events.size();
        out->cache_bytes = w->cache.bytes;
    }
    w->stats = ages_pcg_exec_stats{};
    return AGES_OK;
}

ages_result exec_run_blocking(ages_plugin_ctx* ctx, ages_pcg_world h, uint64_t budget_ns, int32_t* out_status)
{
    World* w = find_world(ctx, h);
    if (!w) return ctx ? AGES_ERR_INVALID_HANDLE : AGES_ERR_INVALID_ARG;
    const ages_host_api* api = w->host.api();
    const uint64_t start = api->time_ns(api->user);
    uint32_t workers = api->worker_count ? api->worker_count(api->user) : 1;
    if (!workers || !api->parallel_for) workers = 1;
    if (workers > kMaxWorkers) workers = kMaxWorkers;

    int32_t status = AGES_PCG_STATUS_IDLE;
    for (;;) {
        ages_pcg_exec_params params = {};
        params.size = sizeof params;
        params.version = AGES_PCG_EXEC_PARAMS_VERSION;
        params.worker_count = workers;
        ages_pcg_exec_plan plan = {};
        plan.size = sizeof plan;
        ages_result r = exec_begin(ctx, h, &params, &plan);
        if (r < 0) return r;
        status = plan.status;
        if (status != AGES_PCG_STATUS_WORK) break;
        if (plan.work_count) {
            BlockingJob job = {ctx, h};
            if (api->parallel_for && api->worker_count) api->parallel_for(api->user, plan.work_count, 1, blocking_range, &job);
            else blocking_range(&job, 0, plan.work_count, 0);
        }
        r = exec_end(ctx, h, nullptr);
        if (r < 0) return r;
        if (budget_ns && api->time_ns(api->user) - start >= budget_ns) break;
    }
    if (out_status) *out_status = status;
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
