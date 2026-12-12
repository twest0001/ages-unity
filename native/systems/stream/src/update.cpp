// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame: update_begin, update_range, update_end (DESIGN.md §5).
//
// A frame that queries visits the cells its sources can reach, plus every cell
// that is loaded or busy. A frame that skips the query (nothing changed) visits
// only cells whose wanted state differs from their current one. Everything is
// walked in index order, so the command stream is deterministic.
#include "src/world.hpp"

#include <math.h>

#include <algorithm>

#include "ages/core/dmath.hpp"
#include "epic/layer_state.hpp"
#include "epic/stream_perf.hpp"
#include "epic/stream_policy.hpp"

namespace ages {
namespace stream {

namespace dm = ages::dmath;

namespace {

constexpr float kDummyRange = 1e6f;  // shape_to_sector only needs a non-zero radius

bool finite3(ages_vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool finite4(ages_quat q) { return isfinite(q.x) && isfinite(q.y) && isfinite(q.z) && isfinite(q.w); }

bool is_hide(uint32_t op) { return op == AGES_STREAM_OP_DEACTIVATE || op == AGES_STREAM_OP_UNLOAD; }

float outside(float x, float lo, float hi) { return x < lo ? lo - x : x > hi ? x - hi : 0.0f; }

template <class T>
bool copy_view(Array<T>* out, ages_cview view, uint32_t max)
{
    if (view.count > max) return false;
    if (view.count && (!view.data || view.stride < sizeof(T))) return false;
    if (!out->resize(uint32_t(view.count))) return false;
    const uint8_t* data = static_cast<const uint8_t*>(view.data);
    for (uint32_t i = 0; i < out->size(); ++i) memcpy(&(*out)[i], data + uint64_t(i) * view.stride, sizeof(T));
    return true;
}

bool inputs_valid(const World& w)
{
    for (const ages_stream_shape& s : w.shapes) {
        if (!finite3(s.local_offset) || !finite4(s.local_rotation)) return false;
        if (s.flags & AGES_STREAM_SHAPE_GRID_RANGE) {
            if (!(s.range_scale >= 0.0f) || !isfinite(s.range_scale)) return false;
        } else if (!(s.radius >= 0.0f) || !isfinite(s.radius)) {
            return false;
        }
        if ((s.flags & AGES_STREAM_SHAPE_SECTOR) && !(s.sector_angle >= 0.0f && isfinite(s.sector_angle)))
            return false;
    }
    for (uint32_t i = 0; i < w.sources.size(); ++i) {
        const ages_stream_source& s = w.sources[i];
        if (!finite3(s.position) || !finite4(s.rotation) || !finite3(s.velocity)) return false;
        if (!(s.extra_radius >= 0.0f) || !isfinite(s.extra_radius)) return false;
        if (s.target_state != AGES_STREAM_LOADED && s.target_state != AGES_STREAM_ACTIVATED) return false;
        if (s.priority < 0 || s.priority > 255) return false;
        if (uint64_t(s.shape_first) + s.shape_count > w.shapes.size() && s.shape_count != 0) return false;
        for (uint32_t k = 0; k < i; ++k)
            if (w.sources[k].id == s.id) return false;
    }
    return true;
}

// The history entry to drop when the table is full: the least recently seen one
// that belongs to none of this frame's sources (there are always more entries
// than sources).
uint32_t oldest_unused_history(const World& w)
{
    uint32_t oldest = UINT32_MAX;
    for (uint32_t k = 0; k < w.history.size(); ++k) {
        bool used = false;
        for (const ages_stream_source& s : w.sources) used = used || s.id == w.history[k].id;
        if (used) continue;
        if (oldest == UINT32_MAX || w.history[k].velocity.last_time < w.history[oldest].velocity.last_time) oldest = k;
    }
    return oldest;
}

// Velocity history and the quantized location of every source, in input order.
void update_history(World* w, double time)
{
    const float mpu = w->host.space().meters_per_unit;
    const float teleport = w->config.teleport_distance_m / mpu;
    const float reset = w->config.velocity_reset_time;
    const float location_quantum = w->config.quantize_location_m / mpu;

    uint32_t kept = 0;
    for (uint32_t i = 0; i < w->history.size(); ++i)
        if (!(time - w->history[i].velocity.last_time > double(reset))) w->history[kept++] = w->history[i];
    w->history.resize(kept);

    w->velocities.resize(w->sources.size());
    for (uint32_t i = 0; i < w->sources.size(); ++i) {
        const ages_stream_source& s = w->sources[i];
        uint32_t at = 0;
        while (at < w->history.size() && w->history[at].id != s.id) ++at;
        const bool known = at < w->history.size();
        if (!known) {
            if (w->history.size() >= kMaxHistory) w->history.remove_at(oldest_unused_history(*w));
            SourceRecord r = {};
            r.id = s.id;
            r.quantized.location = s.position;
            r.quantized.rotation = dm::quat_normalize(s.rotation);
            w->history.push(r);
            at = w->history.size() - 1;
        }
        SourceRecord& r = w->history[at];
        if (s.flags & AGES_STREAM_SRC_TELEPORTED) r.velocity.seen = 0;
        const ages_vec3 derived = average_velocity(&r.velocity, s.position, time, teleport, reset);
        w->velocities[i] = (s.flags & AGES_STREAM_SRC_HOST_VELOCITY) ? s.velocity : derived;
        if (known) update_quantized(&r.quantized, s.position, s.rotation, location_quantum,
                                    w->config.quantize_rotation);
    }
}

uint64_t query_hash(const World& w)
{
    const float location_quantum = w.config.quantize_location_m / w.host.space().meters_per_unit;
    uint64_t h = 14695981039346656037ull;
    h = hash_bytes(h, &w.layer_epoch, sizeof w.layer_epoch);
    h = hash_bytes(h, &w.config_epoch, sizeof w.config_epoch);
    const uint32_t count = w.sources.size();
    h = hash_bytes(h, &count, sizeof count);
    for (const ages_stream_source& s : w.sources) {
        uint32_t at = 0;
        while (w.history[at].id != s.id) ++at;  // update_history added every id
        h = hash_source(h, s, w.shapes.data(), w.history[at].quantized, location_quantum);
    }
    return h;
}

void prepare_shapes(World* w)
{
    const ages_space& space = w->host.space();
    w->prepared.clear();
    w->prepared_sources.clear();
    for (uint32_t i = 0; i < w->sources.size(); ++i) {
        const ages_stream_source& s = w->sources[i];
        const bool force_2d = (s.flags & AGES_STREAM_SRC_FORCE_2D) != 0;
        uint64_t grids = s.grid_mask ? s.grid_mask : ~0ull;
        if (s.flags & AGES_STREAM_SRC_EXCLUDE_GRIDS) grids = ~s.grid_mask;

        PreparedSource ps = {};
        w->space->to_ground(w->velocities[i], ps.velocity_cm);
        for (float& v : ps.velocity_cm) v *= space.meters_per_unit * 100.0f;
        ps.priority = s.priority;
        ps.target = s.target_state;
        ps.block_on_slow = (s.flags & AGES_STREAM_SRC_BLOCK_ON_SLOW) != 0;
        ps.velocity_sort = (s.flags & AGES_STREAM_SRC_VELOCITY_SORT) != 0;
        w->prepared_sources.push(ps);

        const uint32_t shape_count = s.shape_count ? s.shape_count : 1;
        for (uint32_t k = 0; k < shape_count; ++k) {
            const ages_stream_shape* shape = s.shape_count ? &w->shapes[s.shape_first + k] : nullptr;
            SphericalSector sector;
            if (!shape_to_sector(space, s, shape, kDummyRange, force_2d, &sector)) continue;
            if (w->prepared.size() >= kMaxShapes + kMaxSources) break;  // sources may share shapes
            PreparedShape p = {};
            w->space->to_ground(sector.center, p.center);
            w->space->to_ground(sector.axis, p.axis);
            p.is_sector = !sector_is_sphere(sector.angle);
            p.sector = make_sector_test(p.axis[0], p.axis[1], sector.angle);
            p.grid_range = !shape || (shape->flags & AGES_STREAM_SHAPE_GRID_RANGE);
            p.radius = p.grid_range ? 0.0f : shape->radius;
            p.range_scale = shape && p.grid_range ? shape->range_scale : 1.0f;
            p.extra = s.extra_radius;
            p.grids = grids;
            p.source = i;
            p.force_2d = force_2d;
            w->prepared.push(p);
        }
    }
}

float shape_base_radius(const PreparedShape& p, const ages_stream_grid_desc& grid)
{
    return p.grid_range ? grid.loading_range * p.range_scale : p.radius;
}

// Cells worth testing: everything a shape's (hysteresis) sphere touches, plus
// every cell that is loaded or busy and the always-loaded ones.
void collect_candidates(World* w)
{
    Layout& l = *w->layout;
    const float scale = w->config.unload_range_scale > 1.0f ? w->config.unload_range_scale : 1.0f;
    BitSet& set = w->candidate_set;
    set.copy(w->live);
    for (uint32_t c : l.always_loaded) set.set(c);
    const auto mark = [&set](uint32_t c) { set.set(c); };
    for (const PreparedShape& p : w->prepared) {
        for (uint32_t g = 0; g < l.grid_count; ++g) {
            if (!((p.grids >> g) & 1)) continue;
            const float base = shape_base_radius(p, l.grids[g]);
            if (!(base + p.extra > 0.0f)) continue;
            const float radius = base * scale + p.extra;
            if (l.flat[g].size()) l.flat[g].for_each_in_sphere(p.center, radius, mark);
            if (l.solid[g].size()) l.solid[g].for_each_in_sphere(p.center, radius, mark, p.force_2d ? 2 : 3);
        }
    }
    w->candidates.clear();
    set.for_each([w](uint32_t c) { w->candidates.push(c); });
    w->results.resize(w->candidates.size());
    for (CandidateResult& r : w->results) r.done = 0;
}

// The exact tests and priority terms of one cell against every shape.
CellQuery query_cell(const World& w, uint32_t c)
{
    CellQuery q = {CellSourceInfo(), 0, 0};
    const Layout& l = *w.layout;
    const CellGeom& g = l.geom[c];
    if (g.flags & AGES_STREAM_CELL_ALWAYS_LOADED) {
        q.info.source_priority = 0;
        q.info.spatial = 0.0f;
        q.range = q.keep = AGES_STREAM_ACTIVATED;
        return q;
    }
    const ages_stream_grid_desc& grid = l.grids[g.grid];
    const float scale = w.config.unload_range_scale > 1.0f ? w.config.unload_range_scale : 1.0f;
    const bool flat = (g.flags & AGES_STREAM_CELL_2D) != 0;
    const bool z_culling = (grid.flags & AGES_STREAM_GRID_Z_CULLING) != 0;
    const bool cell_blocks = (w.config.flags & AGES_STREAM_CFG_BLOCK_ON_SLOW) &&
                             ((g.flags & AGES_STREAM_CELL_BLOCK_ON_SLOW) ||
                              (grid.flags & AGES_STREAM_GRID_BLOCK_ON_SLOW));
    const float extent_u = g.max[0] - g.min[0], extent_v = g.max[1] - g.min[1];
    const float half = 0.5f * (extent_u < extent_v ? extent_u : extent_v);

    for (const PreparedShape& p : w.prepared) {
        if (!((p.grids >> g.grid) & 1)) continue;
        const float base = shape_base_radius(p, grid);
        const float radius = base + p.extra;
        if (!(radius > 0.0f)) continue;
        const float keep_radius = base * scale + p.extra;

        const float du = outside(p.center[0], g.min[0], g.max[0]);
        const float dv = outside(p.center[1], g.min[1], g.max[1]);
        float dh = 0.0f;
        if (!p.force_2d) {
            if (!flat) dh = outside(p.center[2], g.min[2], g.max[2]);
            else if (z_culling) dh = outside(p.center[2], g.content_min[2], g.content_max[2]);
        }
        const float dist_sq = du * du + dv * dv + dh * dh;
        if (dist_sq > keep_radius * keep_radius) continue;
        if (p.is_sector && !sector_angle_intersects_box(p.sector, p.center[0], p.center[1], g.min, g.max)) continue;

        const PreparedSource& s = w.prepared_sources[p.source];
        if (s.target > q.keep) q.keep = int8_t(s.target);
        if (dist_sq <= radius * radius && s.target > q.range) q.range = int8_t(s.target);

        const float cu = p.center[0] - (g.min[0] * 0.5f + g.max[0] * 0.5f);
        const float cv = p.center[1] - (g.min[1] * 0.5f + g.max[1] * 0.5f);
        const float ch = flat || p.force_2d ? 0.0f : p.center[2] - (g.min[2] * 0.5f + g.max[2] * 0.5f);
        const float ratio =
            streaming_ratio(dm::sqrt(cu * cu + cv * cv + ch * ch), half, grid.loading_range, dist_sq == 0.0f);

        SourceContribution contribution = {};
        contribution.priority = s.priority;
        contribution.block_on_slow = s.block_on_slow;
        contribution.velocity_sort = s.velocity_sort;
        contribution.radius = radius;
        float content_min[3], content_max[3];
        for (int i = 0; i < 3; ++i) {
            contribution.velocity_cm[i] = s.velocity_cm[i];
            contribution.center[i] = p.center[i];
            contribution.axis[i] = p.axis[i];
            content_min[i] = g.content_min[i];
            content_max[i] = g.content_max[i];
        }
        if (p.force_2d) content_min[2] = content_max[2] = p.center[2];
        append_source_info(&q.info, contribution, content_min, content_max, cell_blocks, ratio);
    }
    return q;
}

// A proxy can only be seen while the cell holding it is active and staying so.
bool proxy_capable(const World& w, uint32_t p)
{
    if (!(w.config.flags & AGES_STREAM_CFG_PROXIES)) return false;
    const uint32_t host_cell = w.layout->proxies[p].proxy_cell;
    const CellState& h = w.cells[host_cell];
    return h.current == AGES_STREAM_ACTIVATED && !is_hide(h.pending) &&
           w.layer_state(host_cell) == AGES_STREAM_ACTIVATED;
}

bool min_resident_ok(const World& w, const CellState& s)
{
    return w.config.min_resident_frames == 0 ||
           uint32_t(w.frame) - s.state_frame >= w.config.min_resident_frames;
}

struct Emitter {
    uint8_t* data;
    uint64_t stride;
    uint64_t capacity;
    uint64_t count;
    uint32_t deferred;

    bool room(uint64_t n) const { return count + n <= capacity; }
    void write(const ages_stream_command& c) { memcpy(data + count++ * stride, &c, sizeof c); }
};

bool emit_proxy(World* w, Emitter* out, uint32_t p, uint32_t op)
{
    if (!out->room(1)) {
        ++out->deferred;
        return false;
    }
    const ages_stream_proxy_desc& d = w->layout->proxies[p];
    ages_stream_command c = {};
    c.payload = d.payload;
    c.key = w->layout->cells[d.proxy_cell].key;
    c.op = op;
    c.index = p;
    c.flags = (w->cells[d.source_cell].flags & kCellBlocking) ? AGES_STREAM_CMD_BLOCKING : 0u;
    out->write(c);
    w->set_proxy(p, op == AGES_STREAM_OP_PROXY_SHOW    ? kProxyShown
                    : op == AGES_STREAM_OP_PROXY_WARMUP ? kProxyWarming
                                                        : kProxyHidden);
    return true;
}

void issue_cell(World* w, Emitter* out, const CellOp& op)
{
    const uint32_t c = op.key.cell;
    CellState& s = w->cells[c];
    const ages_stream_cell_desc& d = w->layout->cells[c];
    ages_stream_command cmd = {};
    cmd.payload = d.payload;
    cmd.key = d.key;
    cmd.op = op.op;
    cmd.index = c;
    const float spatial = w->query[c].info.spatial;
    cmd.priority = spatial != kNoValue ? spatial : __builtin_inff();
    if (s.flags & kCellBlocking) cmd.flags |= AGES_STREAM_CMD_BLOCKING;
    if (w->always_loaded(c)) cmd.flags |= AGES_STREAM_CMD_ALWAYS_LOADED;
    if (op.retry) cmd.flags |= AGES_STREAM_CMD_RETRY;
    out->write(cmd);
    w->set_pending(c, uint8_t(op.op));
    s.issued_frame = uint32_t(w->frame);
    w->refresh_cell(c);
}

// Decides what one proxy should be doing and emits the change, if any.
void update_proxy(World* w, Emitter* out, uint32_t p, bool blocking)
{
    ProxyState& state = w->proxies[p];
    const ages_stream_proxy_desc& d = w->layout->proxies[p];
    const CellState& source = w->cells[d.source_cell];
    const uint32_t warmup = w->config.proxy_warmup_frames;
    const uint32_t frame = uint32_t(w->frame);
    const bool source_active = source.current == AGES_STREAM_ACTIVATED;
    const bool leaving = source_active && is_hide(source.pending);
    bool sent = true;

    if (!proxy_capable(*w, p)) {
        if (state.state != kProxyHidden) {
            // A holder that is not active has hidden its proxies already.
            if (w->cells[d.proxy_cell].current == AGES_STREAM_ACTIVATED)
                sent = emit_proxy(w, out, p, AGES_STREAM_OP_PROXY_HIDE);
            else w->set_proxy(p, kProxyHidden);
        }
    } else if (proxy_visible(true, source_active && !leaving)) {
        if (state.state != kProxyShown) {
            if (!leaving && should_warmup(blocking, warmup) && prepare_to_warmup(&state.warm, frame, warmup)) {
                if (state.state == kProxyHidden) sent = emit_proxy(w, out, p, AGES_STREAM_OP_PROXY_WARMUP);
            } else {
                sent = emit_proxy(w, out, p, AGES_STREAM_OP_PROXY_SHOW);
            }
        }
    } else if (state.state != kProxyShown && source.pending == 0 && source.wanted < source.current &&
               min_resident_ok(*w, source)) {
        // The source cell is about to hide: warm up while its op is held.
        if (should_warmup(blocking, warmup)) {
            prepare_to_warmup(&state.warm, frame, warmup);
            if (state.state == kProxyHidden) sent = emit_proxy(w, out, p, AGES_STREAM_OP_PROXY_WARMUP);
        }
    } else if (state.state != kProxyHidden) {
        sent = emit_proxy(w, out, p, AGES_STREAM_OP_PROXY_HIDE);
    }
    state.retry = !sent;
    w->proxy_retry.assign(p, !sent);
}

}  // namespace

ages_result world_update_begin(World* w, const ages_stream_frame* frame, ages_cview sources, ages_cview shapes,
                               uint32_t* out_job_count)
{
    if (!frame || !out_job_count) return AGES_ERR_INVALID_ARG;
    *out_job_count = 0;
    if (w->in_update) return AGES_ERR_STATE;
    if (frame->size < sizeof(ages_stream_frame)) return AGES_ERR_INVALID_ARG;
    if (frame->version != 1) return AGES_ERR_VERSION;
    if (!isfinite(frame->time) || !isfinite(frame->delta)) return AGES_ERR_INVALID_ARG;
    if (!copy_view(&w->sources, sources, kMaxSources) || !copy_view(&w->shapes, shapes, kMaxShapes) ||
        !inputs_valid(*w))
        return AGES_ERR_INVALID_ARG;

    w->frame_info = *frame;
    if (w->layers_dirty) w->resolve_layers();
    update_history(w, frame->time);

    const uint64_t hash = query_hash(*w);
    const bool skip = (w->config.flags & AGES_STREAM_CFG_SKIP_UNCHANGED) && w->has_query_hash &&
                      hash == w->query_hash && !(frame->flags & AGES_STREAM_FRAME_FORCE_UPDATE);
    w->querying = !skip;
    w->query_hash = hash;
    w->has_query_hash = 1;
    if (w->querying) {
        prepare_shapes(w);
        collect_candidates(w);
    } else {
        w->candidates.clear();
        w->results.clear();
    }
    w->in_update = true;
    *out_job_count = w->candidates.size();
    return AGES_OK;
}

ages_result world_update_range(World* w, uint32_t begin, uint32_t end)
{
    if (!w->in_update) return AGES_ERR_STATE;
    if (begin > end || end > w->candidates.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        w->results[i].query = query_cell(*w, w->candidates[i]);
        w->results[i].done = 1;
    }
    return AGES_OK;
}

ages_result world_update_end(World* w, ages_view commands, ages_stream_frame_result* out)
{
    if (!w->in_update) return AGES_ERR_STATE;
    if (!out || out->size < sizeof(ages_stream_frame_result)) return AGES_ERR_INVALID_ARG;
    if (commands.count && (!commands.data || commands.stride < sizeof(ages_stream_command)))
        return AGES_ERR_INVALID_ARG;
    for (const CandidateResult& r : w->results)
        if (!r.done) return AGES_ERR_STATE;  // an update_range call is missing

    const Layout& l = *w->layout;
    const ages_stream_config& cfg = w->config;
    const uint32_t frame = uint32_t(w->frame);
    const bool blocking = (w->frame_info.flags & AGES_STREAM_FRAME_BLOCKING) != 0;
    const bool low_perf = (w->frame_info.flags & AGES_STREAM_FRAME_LOW_PERF) != 0;

    // 1. Take the query results.
    if (w->querying) {
        w->queried.for_each([w](uint32_t c) {
            w->query[c] = CellQuery{CellSourceInfo(), 0, 0};
            w->dirty.set(c);
        });
        w->queried.clear();
        for (uint32_t i = 0; i < w->candidates.size(); ++i) {
            const uint32_t c = w->candidates[i];
            const CellQuery& q = w->results[i].query;
            w->query[c] = q;
            w->dirty.set(c);
            if (q.range || q.keep || q.info.source_priority != 255 || q.info.dist_sq != kNoValue) w->queried.set(c);
        }
    }
    if (w->full_refresh) {
        w->dirty.add(w->live);
        w->dirty.add(w->queried);
    }

    // 2. Wanted state of every cell whose inputs changed.
    w->proxy_check.clear();
    const auto check_proxies = [w, &l](uint32_t c) {
        for (uint32_t i = l.by_source.first[c]; i < l.by_source.first[c + 1]; ++i)
            w->proxy_check.set(l.by_source.items[i]);
        for (uint32_t i = l.by_host.first[c]; i < l.by_host.first[c + 1]; ++i)
            w->proxy_check.set(l.by_host.items[i]);
    };
    w->dirty.for_each([&](uint32_t c) {
        const CellQuery& q = w->query[c];
        const CellState& s = w->cells[c];
        int32_t range = w->always_loaded(c) ? AGES_STREAM_ACTIVATED : q.range;
        // Hysteresis: a loaded cell just out of range keeps what it has, up to
        // the target of the source that is still near.
        const int32_t held = s.current < q.keep ? s.current : q.keep;
        if (s.current >= AGES_STREAM_LOADED) range = merge_target(range, held);
        const int32_t allowed = w->layer_state(c);
        w->set_wanted(c, int8_t(range < allowed ? range : allowed));
        w->refresh_cell(c);
        check_proxies(c);
    });
    w->dirty.clear();

    // 3. What each open cell needs.
    w->ops_hide.clear();
    w->ops_activate.clear();
    w->ops_load.clear();
    PerfThresholds thresholds = {cfg.slow_ratio, cfg.slow_warning_factor, cfg.block_ratio, cfg.block_warning_factor};
    int32_t performance = AGES_STREAM_PERF_GOOD;
    float slow_ratio = kNoValue;
    bool should_block = false;
    w->unsettled.for_each([&](uint32_t c) {
        CellState& s = w->cells[c];
        const CellSourceInfo& info = w->query[c].info;
        check_proxies(c);
        s.flags &= uint8_t(~kCellBlocking);
        const bool always = w->always_loaded(c);
        if (s.wanted > s.current && !always && info.slow_ratio != kNoValue) {
            bool block = false;
            const int32_t perf = cell_performance(thresholds, info.slow_ratio, info.blocking != 0, info.block_ratio,
                                                  &block);
            if (perf > performance) performance = perf;
            if (info.slow_ratio < slow_ratio) slow_ratio = info.slow_ratio;
            if (block) {
                s.flags |= kCellBlocking;
                should_block = true;
            }
        }
        if (s.pending != 0) return;  // one op per cell: wait for the report
        const bool failed = (s.flags & kCellFailed) != 0;
        if (failed) {
            if (frame < s.retry_frame) return;
            if (s.wanted == AGES_STREAM_UNLOADED) {
                s.flags &= uint8_t(~kCellFailed);
                w->refresh_cell(c);
                return;
            }
        }
        const uint32_t op = policy_op(s.current, s.wanted);
        if (op == AGES_STREAM_OP_NONE) return;
        if (is_hide(op) && !min_resident_ok(*w, s)) return;
        const uint32_t grid = l.geom[c].grid;
        const bool cell_blocks = (l.geom[c].flags & AGES_STREAM_CELL_BLOCK_ON_SLOW) ||
                                 (l.grids[grid].flags & AGES_STREAM_GRID_BLOCK_ON_SLOW);
        if (skip_for_performance(low_perf, op, cell_blocks)) return;
        if (is_hide(op) && s.current == AGES_STREAM_ACTIVATED) {
            // Hold the op until the proxies that will stand in are ready.
            bool hold = false;
            for (uint32_t i = l.by_source.first[c]; i < l.by_source.first[c + 1]; ++i) {
                const uint32_t p = l.by_source.items[i];
                if (w->proxies[p].state == kProxyShown || !proxy_capable(*w, p)) continue;
                if (should_warmup(blocking, cfg.proxy_warmup_frames) &&
                    prepare_to_warmup(&w->proxies[p].warm, frame, cfg.proxy_warmup_frames))
                    hold = true;
            }
            if (hold) return;
        }
        CellOp entry = {};
        entry.key.source_priority = always ? 0 : info.source_priority;
        entry.key.level = l.cells[c].level;
        entry.key.priority = l.priority[c];
        entry.key.grid_priority = l.grids[grid].priority;
        // A NaN here (absurdly large host input) would break the sort.
        entry.key.spatial = info.spatial == info.spatial ? info.spatial : kNoValue;
        entry.key.cell = c;
        entry.op = op;
        entry.retry = failed;
        if (is_hide(op)) w->ops_hide.push(entry);
        else if (op == AGES_STREAM_OP_ACTIVATE) w->ops_activate.push(entry);
        else w->ops_load.push(entry);
    });

    const auto by_key = [](const CellOp& a, const CellOp& b) { return sort_before(a.key, b.key); };
    std::sort(w->ops_hide.begin(), w->ops_hide.end(), by_key);
    std::sort(w->ops_activate.begin(), w->ops_activate.end(), by_key);
    // Loads that will be activated take the load budget first.
    std::sort(w->ops_load.begin(), w->ops_load.end(), [w](const CellOp& a, const CellOp& b) {
        const bool aa = w->cells[a.key.cell].wanted == AGES_STREAM_ACTIVATED;
        const bool ba = w->cells[b.key.cell].wanted == AGES_STREAM_ACTIVATED;
        return aa != ba ? aa : sort_before(a.key, b.key);
    });

    // 4. Emit within the budgets: deactivate and unload, activate, load, proxies.
    Emitter emit = {static_cast<uint8_t*>(commands.data), commands.stride, commands.count, 0, 0};
    uint32_t deactivates = 0, unloads = 0, activates = 0;
    uint64_t reserved = 0;  // slots for the proxies that replace hidden cells
    uint32_t hidden = 0;    // ops_hide entries issued, moved to the front
    for (uint32_t i = 0; i < w->ops_hide.size(); ++i) {
        const CellOp op = w->ops_hide[i];
        const uint32_t c = op.key.cell;
        const bool exempt = blocking || w->always_loaded(c);
        const bool deactivate = op.op == AGES_STREAM_OP_DEACTIVATE;
        const uint32_t cap = deactivate ? cfg.max_deactivates_per_frame : cfg.max_unloads_per_frame;
        uint32_t& used = deactivate ? deactivates : unloads;
        if (!exempt && cap != 0 && used >= cap) continue;
        uint64_t shows = 0;
        if (w->cells[c].current == AGES_STREAM_ACTIVATED)
            for (uint32_t k = l.by_source.first[c]; k < l.by_source.first[c + 1]; ++k) {
                const uint32_t p = l.by_source.items[k];
                shows += w->proxies[p].state != kProxyShown && proxy_capable(*w, p);
            }
        if (!emit.room(reserved + 1 + shows)) {
            ++emit.deferred;
            continue;
        }
        reserved += shows;
        issue_cell(w, &emit, op);
        if (!exempt) ++used;
        w->ops_hide[hidden++] = op;
    }
    for (const CellOp& op : w->ops_activate) {
        const bool exempt = blocking || w->always_loaded(op.key.cell);
        if (!exempt && cfg.max_activates_per_frame != 0 && activates >= cfg.max_activates_per_frame) continue;
        if (!emit.room(reserved + 1)) {
            ++emit.deferred;
            continue;
        }
        issue_cell(w, &emit, op);
        if (!exempt) ++activates;
    }
    LoadBudget loads(cfg.max_loads_in_flight, w->count_loading, blocking);
    for (const CellOp& op : w->ops_load) {
        if (!emit.room(reserved + 1)) {
            ++emit.deferred;
            continue;
        }
        if (!loads.take(w->always_loaded(op.key.cell))) continue;
        issue_cell(w, &emit, op);
    }
    // Proxies of cells hidden this frame first: their slots are reserved.
    for (uint32_t i = 0; i < hidden; ++i) {
        const uint32_t c = w->ops_hide[i].key.cell;
        for (uint32_t k = l.by_source.first[c]; k < l.by_source.first[c + 1]; ++k)
            update_proxy(w, &emit, l.by_source.items[k], blocking);
    }
    w->proxy_check.add(w->warming);
    w->proxy_check.add(w->proxy_retry);
    if (w->full_refresh)
        for (uint32_t p = 0; p < w->proxies.size(); ++p) w->proxy_check.set(p);
    w->proxy_check.for_each([&](uint32_t p) { update_proxy(w, &emit, p, blocking); });

    const uint32_t size = out->size, version = out->version;
    *out = ages_stream_frame_result{};
    out->size = size;
    out->version = version;
    out->command_count = emit.count;
    out->deferred_count = emit.deferred;
    out->loads_in_flight = w->count_loading;
    out->cells_wanted = w->count_wanted;
    out->cells_loaded = w->count_loaded;
    out->cells_activated = w->count_activated;
    out->proxies_visible = w->count_shown;
    out->performance = performance;
    out->flags = (w->querying ? AGES_STREAM_RESULT_QUERIED : 0u) | (should_block ? AGES_STREAM_RESULT_BLOCK : 0u) |
                 (emit.deferred ? AGES_STREAM_RESULT_DEFERRED : 0u);
    out->slow_ratio = slow_ratio != kNoValue ? slow_ratio : 1.0f;
    w->last_result = *out;

    w->full_refresh = false;
    ++w->frame;
    w->in_update = false;
    return AGES_OK;
}

}  // namespace stream
}  // namespace ages
