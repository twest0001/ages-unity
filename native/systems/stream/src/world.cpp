// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World setup and the calls between frames. The frame itself is in update.cpp.
#include "src/world.hpp"

#include <math.h>

#include "ages/core/dmath.hpp"
#include "epic/layer_state.hpp"
#include "epic/stream_perf.hpp"
#include "epic/stream_policy.hpp"

namespace ages {
namespace stream {

namespace {
constexpr const char* kLog = "stream";
}

bool World::init(Host h, const Space* s, Layout* l)
{
    host = h;
    space = s;
    layout = l;
    const uint32_t n = l->cells.size(), np = l->proxies.size(), nl = l->layers.size();
    cells.init(h);
    query.init(h);
    proxies.init(h);
    layer_requested.init(h);
    layer_effective.init(h);
    history.init(h);
    sources.init(h);
    shapes.init(h);
    velocities.init(h);
    prepared.init(h);
    prepared_sources.init(h);
    candidates.init(h);
    results.init(h);
    ops_hide.init(h);
    ops_activate.init(h);
    ops_load.init(h);
    // Everything a frame needs is allocated here, so a frame cannot run out of
    // memory halfway.
    if (!cells.resize(n) || !query.resize(n) || !proxies.resize(np) || !layer_requested.resize(nl) ||
        !layer_effective.resize(nl) || !history.reserve(kMaxHistory) || !sources.reserve(kMaxSources) ||
        !shapes.reserve(kMaxShapes) || !velocities.reserve(kMaxSources) ||
        !prepared.reserve(kMaxShapes + kMaxSources) || !prepared_sources.reserve(kMaxSources) ||
        !candidates.reserve(n) || !results.reserve(n) || !ops_hide.reserve(n) || !ops_activate.reserve(n) ||
        !ops_load.reserve(n))
        return false;
    if (!queried.init(h, n) || !live.init(h, n) || !dirty.init(h, n) || !unsettled.init(h, n) ||
        !candidate_set.init(h, n) || !warming.init(h, np) || !proxy_retry.init(h, np) || !proxy_check.init(h, np))
        return false;
    for (uint32_t c = 0; c < n; ++c) query[c] = CellQuery{CellSourceInfo(), 0, 0};
    for (uint32_t p = 0; p < np; ++p) proxies[p] = ProxyState{kProxyHidden, 0, WarmupState()};
    for (uint32_t i = 0; i < nl; ++i) layer_requested[i] = int8_t(l->layers[i].initial_state);
    resolve_layers();
    return true;
}

void World::resolve_layers()
{
    resolve_effective_layers(layout->layer_order.data(), layout->layer_parents.data(), layer_requested.data(),
                             layer_requested.size(), layer_effective.data());
    layers_dirty = false;
}

int32_t World::layer_state(uint32_t c) const
{
    const ages_stream_cell_desc& d = layout->cells[c];
    return resolve_cell_layer_state(layer_effective.data(), layout->layer_indices.data() + d.layer_first,
                                    d.layer_count, (layout->flags & AGES_STREAM_LAYOUT_LAYER_AND) != 0);
}

void World::rebuild_derived()
{
    queried.clear();
    live.clear();
    dirty.clear();
    unsettled.clear();
    warming.clear();
    proxy_retry.clear();
    count_wanted = count_loaded = count_activated = count_loading = count_pending_loads = count_shown = 0;
    for (uint32_t c = 0; c < cells.size(); ++c) {
        const CellState& s = cells[c];
        count_wanted += s.wanted > 0;
        count_loaded += s.current > 0;
        count_activated += s.current == AGES_STREAM_ACTIVATED;
        if (s.pending == AGES_STREAM_OP_LOAD) {
            ++count_pending_loads;
            if (!always_loaded(c)) ++count_loading;
        }
        const CellQuery& q = query[c];
        if (q.range || q.keep || q.info.source_priority != 255 || q.info.dist_sq != kNoValue) queried.set(c);
        refresh_cell(c);
    }
    for (uint32_t p = 0; p < proxies.size(); ++p) {
        count_shown += proxies[p].state == kProxyShown;
        warming.assign(p, proxies[p].state == kProxyWarming);
        proxy_retry.assign(p, proxies[p].retry != 0);
    }
    full_refresh = true;
}

void default_config(ages_stream_config* out)
{
    *out = ages_stream_config{};
    out->size = sizeof(ages_stream_config);
    out->version = 1;
    out->flags = AGES_STREAM_CFG_PROXIES | AGES_STREAM_CFG_SKIP_UNCHANGED | AGES_STREAM_CFG_BLOCK_ON_SLOW;
    out->max_loads_in_flight = kMaxLoadingCells;
    out->max_activates_per_frame = 2;
    out->proxy_warmup_frames = kProxyWarmupFrames;
    out->retry_delay_frames = 30;
    out->unload_range_scale = 1.0f;
    out->slow_ratio = kSlowStreamingRatio;
    out->slow_warning_factor = kSlowStreamingWarningFactor;
    out->block_ratio = kBlockOnSlowStreamingRatio;
    out->block_warning_factor = kBlockOnSlowStreamingWarningFactor;
    out->teleport_distance_m = 100.0f;
    out->quantize_location_m = 4.0f;
    out->quantize_rotation = 10.0f * dmath::kPi / 180.0f;
    out->velocity_reset_time = 5.0f;
}

ages_result check_config(const ages_stream_config* c)
{
    if (!c || c->size < sizeof(ages_stream_config)) return AGES_ERR_INVALID_ARG;
    if (c->version != 1) return AGES_ERR_VERSION;
    const float values[] = {c->unload_range_scale, c->slow_ratio,           c->slow_warning_factor,
                            c->block_ratio,        c->block_warning_factor, c->teleport_distance_m,
                            c->quantize_location_m, c->quantize_rotation,   c->velocity_reset_time};
    for (float v : values)
        if (!(v >= 0.0f) || !isfinite(v)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

ages_result world_report(World* w, ages_cview reports)
{
    if (w->in_update) return AGES_ERR_STATE;
    if (reports.count == 0) return AGES_OK;
    if (!reports.data || reports.stride < sizeof(ages_stream_cell_report)) return AGES_ERR_INVALID_ARG;
    const uint8_t* data = static_cast<const uint8_t*>(reports.data);
    const auto at = [&](uint64_t i) {
        ages_stream_cell_report r;
        memcpy(&r, data + i * reports.stride, sizeof r);
        return r;
    };
    for (uint64_t i = 0; i < reports.count; ++i) {
        const ages_stream_cell_report r = at(i);
        if (r.cell >= w->cells.size() || r.state < AGES_STREAM_FAILED || r.state > AGES_STREAM_ACTIVATED)
            return AGES_ERR_INVALID_ARG;
    }

    const uint32_t frame = uint32_t(w->frame);
    for (uint64_t i = 0; i < reports.count; ++i) {
        const ages_stream_cell_report r = at(i);
        const uint32_t c = r.cell;
        CellState& s = w->cells[c];
        if (r.state == AGES_STREAM_FAILED) {
            // The cell counts as unloaded and is tried again later.
            w->set_pending(c, AGES_STREAM_OP_NONE);
            if (s.current != AGES_STREAM_UNLOADED) s.state_frame = frame;
            w->set_current(c, AGES_STREAM_UNLOADED);
            s.flags |= kCellFailed;
            s.retry_frame = frame + w->config.retry_delay_frames;
        } else if (r.state == s.current) {
            // A repeat (the resync after a hot swap), except that "unloaded"
            // for a pending load says the load will not happen.
            if (!(s.pending == AGES_STREAM_OP_LOAD && r.state == AGES_STREAM_UNLOADED)) continue;
            w->set_pending(c, AGES_STREAM_OP_NONE);
        } else {
            // An unload that has only deactivated the cell so far is still on
            // its way; any other change settles or overrides the pending op.
            const bool halfway = s.pending == AGES_STREAM_OP_UNLOAD && s.current == AGES_STREAM_ACTIVATED &&
                                 r.state == AGES_STREAM_LOADED;
            if (!halfway) {
                const bool expected =
                    s.pending == AGES_STREAM_OP_NONE ||
                    (s.pending == AGES_STREAM_OP_LOAD && r.state >= AGES_STREAM_LOADED) ||
                    (s.pending == AGES_STREAM_OP_ACTIVATE && r.state == AGES_STREAM_ACTIVATED) ||
                    (s.pending == AGES_STREAM_OP_DEACTIVATE && r.state == AGES_STREAM_LOADED) ||
                    (s.pending == AGES_STREAM_OP_UNLOAD && r.state == AGES_STREAM_UNLOADED);
                if (!expected)
                    w->host.logf(AGES_LOG_DEBUG, kLog, "cell %u reported %d while op %u was pending", c, r.state,
                                 s.pending);
                w->set_pending(c, AGES_STREAM_OP_NONE);
            }
            w->set_current(c, int8_t(r.state));
            s.state_frame = frame;
            s.flags &= uint8_t(~kCellFailed);
        }
        w->refresh_cell(c);
        w->dirty.set(c);
    }
    return AGES_OK;
}

ages_result world_set_layers(World* w, ages_cview states)
{
    if (w->in_update) return AGES_ERR_STATE;
    if (states.count == 0) return AGES_OK;
    if (!states.data || states.stride < sizeof(ages_stream_layer_state)) return AGES_ERR_INVALID_ARG;
    const uint8_t* data = static_cast<const uint8_t*>(states.data);
    const auto at = [&](uint64_t i) {
        ages_stream_layer_state s;
        memcpy(&s, data + i * states.stride, sizeof s);
        return s;
    };
    for (uint64_t i = 0; i < states.count; ++i) {
        const ages_stream_layer_state s = at(i);
        if (s.layer >= w->layer_requested.size() || s.state < AGES_STREAM_UNLOADED ||
            s.state > AGES_STREAM_ACTIVATED)
            return AGES_ERR_INVALID_ARG;
    }
    bool changed = false;
    for (uint64_t i = 0; i < states.count; ++i) {
        const ages_stream_layer_state s = at(i);
        changed = changed || w->layer_requested[s.layer] != int8_t(s.state);
        w->layer_requested[s.layer] = int8_t(s.state);
    }
    if (changed) {
        ++w->layer_epoch;
        w->layers_dirty = true;
    }
    return AGES_OK;
}

void world_read_cell(const World& w, uint32_t c, ages_stream_cell_runtime* out)
{
    const CellState& s = w.cells[c];
    const CellSourceInfo& info = w.query[c].info;
    const float inf = __builtin_inff();
    out->priority = s.wanted > 0 && info.spatial != kNoValue ? info.spatial : inf;
    out->distance = info.dist_sq != kNoValue ? dmath::sqrt(info.dist_sq) : inf;
    out->current = s.current;
    out->wanted = s.wanted;
    out->pending_op = s.pending;
    out->flags = 0;
    const ProxyLists& lists = w.layout->by_source;
    for (uint32_t i = lists.first[c]; i < lists.first[c + 1]; ++i)
        if (w.proxies[lists.items[i]].state == kProxyShown) out->flags |= AGES_STREAM_CELLRT_PROXY_SHOWN;
    if (s.flags & kCellBlocking) out->flags |= AGES_STREAM_CELLRT_BLOCKING;
    if (s.flags & kCellFailed) out->flags |= AGES_STREAM_CELLRT_RETRYING;
}

void world_fill_info(const World& w, ages_stream_world_info* out)
{
    const Layout& l = *w.layout;
    out->layout_asset_id = l.asset_id;
    out->layout_hash = l.hash;
    out->frame = w.frame;
    out->grid_count = l.grid_count;
    out->layer_count = l.layers.size();
    out->cell_count = l.cells.size();
    out->proxy_count = l.proxies.size();
    out->max_commands = l.cells.size() + l.proxies.size();
    out->_pad0 = 0;
}

}  // namespace stream
}  // namespace ages
