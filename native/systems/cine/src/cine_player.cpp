// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Players: transport controls and advance(). advance runs every player twice:
// once counting records without changing anything, then for real, so a short
// record buffer leaves all state untouched (COMMON.md rules 5 to 8).
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

constexpr uint32_t kMaxSegments = 8;

struct Sink {
    ages_cine_record* out;
    uint32_t count;
    void add(const ages_cine_record& r)
    {
        if (out) out[count] = r;
        ++count;
    }
};

// One stretch of root time swept this advance, in play order.
struct Segment {
    double from, to;
    bool include_from;
    bool loops_after;
};

struct Event {
    double root;
    ages_cine_record record;
};

struct Events {
    Event list[kMaxEvents];
    uint32_t count = 0;
    bool forwards = true;
    void add(double root, const ages_cine_record& r)
    {
        if (count >= kMaxEvents) return;  // dropped alike in both passes
        uint32_t i = count++;
        for (; i > 0 && (forwards ? list[i - 1].root > root : list[i - 1].root < root); --i) list[i] = list[i - 1];
        list[i].root = root;
        list[i].record = r;
        list[i].record.tick = int32_t(floor(root + 0.5));
    }
};

// A stretch of one level's local time and how it maps back to root time:
// root = r0 + local * k.
struct Piece {
    double lo, hi;
    bool lo_in, hi_in;
    double r0, k;
};

bool clip(Piece& p, const ages_cine_section_desc& s)
{
    if (!(s.flags & AGES_CINE_SECTION_NO_START) && s.start_tick > p.lo) {
        p.lo = s.start_tick;
        p.lo_in = true;
    }
    if (!(s.flags & AGES_CINE_SECTION_NO_END) && s.end_tick <= p.hi) {
        p.hi = s.end_tick;
        p.hi_in = false;
    }
    return p.lo < p.hi || (p.lo == p.hi && p.lo_in && p.hi_in);
}

struct Sweep {
    const Linked& linked;
    const FlatSection& f;
    ages_cine_player player;
    Events& events;
    uint32_t chain[AGES_CINE_MAX_DEPTH] = {};
    uint32_t chain_count = 0;
    bool exclusive = false;

    void emit(double root, int32_t type, uint32_t id, int32_t payload_int, float payload_float)
    {
        // A shot hidden by a higher row fires nothing.
        if (exclusive) {
            double local;
            float weight;
            if (!section_time(linked, f, root + 1e-6, &local, &weight)) return;
        }
        ages_cine_record r = {};
        r.player = player;
        r.type = type;
        r.slot = -1;
        r.binding = f.binding;
        r.id = id;
        r.payload_int = payload_int;
        r.payload_float = payload_float;
        events.add(root, r);
    }

    // The keys of this section inside `p`, which is in the section's own time.
    void keys(Piece p)
    {
        const ages_cine_section_desc& s = f.section_desc();
        if (!clip(p, s)) return;
        const AssetView& v = f.asset->view;
        const ages_cine_channel_desc& c = v.channels[s.first_channel];
        if (f.track_desc().type == AGES_CINE_TRACK_AUDIO_TRIGGER) {
            for (uint32_t i = c.first_key; i < c.first_key + c.key_count; ++i) {
                const double t = v.keys[i].tick;
                if ((t > p.lo || (p.lo_in && t == p.lo)) && (t < p.hi || (p.hi_in && t == p.hi)))
                    emit(p.r0 + t * p.k, AGES_CINE_RECORD_TRIGGER, uint32_t(v.keys[i].value), 0, 0.0f);
            }
            return;
        }
        const ages_cine_event_key* ek = v.event_keys + c.first_key;
        uint32_t crossed[64];
        uint32_t n;
        // The sweep takes (from, to] forwards and [to, from) backwards.
        if (events.forwards) {
            const double to = p.hi_in ? p.hi : nextafter(p.hi, p.lo);
            n = ages_cine_epic_sweep_events(ek, c.key_count, p.lo, to, p.lo_in, crossed, 64);
        } else {
            const double from = p.hi_in ? p.hi : nextafter(p.hi, p.lo);
            const double to = p.lo_in ? p.lo : nextafter(p.lo, p.hi);
            n = ages_cine_epic_sweep_events(ek, c.key_count, from, to, 1, crossed, 64);
        }
        for (uint32_t i = 0; i < n && i < 64; ++i) {
            const ages_cine_event_key& k = ek[crossed[i]];
            emit(p.r0 + k.tick * p.k, AGES_CINE_RECORD_EVENT, k.event_id, k.payload_int, k.payload_float);
        }
    }

    // Push `p` down through the remaining sequence sections.
    void walk(uint32_t remaining, Piece p)
    {
        if (remaining == 0) {
            keys(p);
            return;
        }
        const Level& level = linked.levels[chain[remaining - 1]];
        if (!clip(p, level.outer->view.sections[level.section])) return;
        const ages_cine_epic_transform& t = level.transform;
        const double base = t.inner_start + t.start_offset;
        const double length = t.inner_end - base;
        if (!(t.scale > 0.0) || !(length > 0.0)) return;
        // Position past the loop start, in inner ticks.
        const double x0 = (p.lo - t.outer_start) * t.scale + t.first_loop_offset;
        const double x1 = (p.hi - t.outer_start) * t.scale + t.first_loop_offset;
        double first = t.loop ? floor(x0 / length) : 0.0;
        double last = t.loop ? floor(x1 / length) : 0.0;
        if (last > first + 3.0) first = last - 3.0;  // a step longer than 4 loops sweeps the last 4
        const double passes = last - first;
        for (uint32_t i = 0; double(i) <= passes; ++i) {
            const double cycle = events.forwards ? first + i : last - i;
            const double begin = cycle * length, end = begin + length;
            Piece q;
            q.lo = x0 > begin ? x0 : begin;
            q.lo_in = x0 > begin ? p.lo_in : true;
            q.hi = x1 < end ? x1 : end;
            q.hi_in = x1 < end ? p.hi_in : false;
            if (q.lo > q.hi) continue;
            q.lo = base + q.lo - begin;
            q.hi = base + q.hi - begin;
            q.k = p.k / t.scale;
            q.r0 = p.r0 + p.k * (t.outer_start + (begin - base - t.first_loop_offset) / t.scale);
            walk(remaining - 1, q);
        }
    }

    void segment(const Segment& s)
    {
        chain_count = 0;
        exclusive = false;
        for (int32_t i = f.level; i >= 0 && chain_count < AGES_CINE_MAX_DEPTH; i = linked.levels[uint32_t(i)].parent) {
            const Level& level = linked.levels[uint32_t(i)];
            exclusive = exclusive || (level.outer->view.tracks[level.track].flags & AGES_CINE_TRACK_EXCLUSIVE_ROWS);
            chain[chain_count++] = uint32_t(i);
        }
        Piece p;
        p.lo = events.forwards ? s.from : s.to;
        p.hi = events.forwards ? s.to : s.from;
        p.lo_in = events.forwards ? s.include_from : true;
        p.hi_in = events.forwards ? true : s.include_from;
        p.r0 = 0.0;
        p.k = 1.0;
        walk(chain_count, p);
    }
};

double dilation_at(const Linked& l, const Player& p, double time)
{
    for (uint32_t s = 0; s < l.slots.size(); ++s) {
        if (l.slots[s].track_type != AGES_CINE_TRACK_TIME_DILATION) continue;
        double value = 1.0;
        if (!evaluate_value_slot(l, p, s, time, &value) || !finite_d(value)) return 1.0;
        return value > 0.0 ? value : 0.0;
    }
    return 1.0;
}

struct Next {
    double time;
    float rate;
    int32_t status, loops_left, loop_index;
    uint32_t preview;
    uint32_t active_sections;
};

// Move a playing player by `dt`, recording the swept segments.
bool move(const Player& p, const BlobHead& head, double step, Next* next, Segment* segs, uint32_t* count)
{
    const double start = head.start_tick, end = head.end_tick, length = end - start;
    bool include = (p.pending & kPendingStart) != 0;
    // Skip whole cycles of a very long step: only the last ones are swept.
    if (p.loop_mode != AGES_CINE_LOOP_NONE && fabs(step) > 4.0 * length) {
        const double period = p.loop_mode == AGES_CINE_LOOP_PINGPONG ? 2.0 * length : length;
        const int32_t per = p.loop_mode == AGES_CINE_LOOP_PINGPONG ? 2 : 1;
        double cycles = floor(fabs(step) / period) - 1.0;
        if (next->loops_left >= 0 && cycles > next->loops_left / per) cycles = next->loops_left / per;
        if (cycles > 1.0e8) cycles = 1.0e8;
        if (cycles > 0.0) {
            step -= (step > 0.0 ? 1.0 : -1.0) * cycles * period;
            if (next->loops_left > 0) next->loops_left -= int32_t(cycles) * per;
            next->loop_index += int32_t(cycles) * per;
        }
    }
    double t = next->time;
    bool forwards = next->rate >= 0.0f;
    double left = fabs(step);
    while (*count < kMaxSegments) {
        const bool inside = forwards ? t + left < end : t - left >= start;
        Segment& s = segs[(*count)++];
        s.from = t;
        s.include_from = include;
        s.loops_after = false;
        if (inside) {
            t = forwards ? t + left : t - left;
            s.to = t;
            next->time = t;
            return false;
        }
        // The end is exclusive, the start inclusive.
        s.to = forwards ? nextafter(end, start) : start;
        left -= forwards ? end - t : t - start;
        if (left < 0.0) left = 0.0;
        if (p.loop_mode == AGES_CINE_LOOP_NONE || next->loops_left == 0) break;
        if (next->loops_left > 0) --next->loops_left;
        ++next->loop_index;
        s.loops_after = true;
        if (p.loop_mode == AGES_CINE_LOOP_PINGPONG) {
            next->rate = -next->rate;
            forwards = !forwards;
            t = forwards ? start : end - 1.0;
            include = false;
        } else {
            t = forwards ? start : end - 1.0;
            include = true;
        }
    }
    next->time = forwards ? end - 1.0 : start;
    return true;
}

ages_cine_record plain_record(ages_cine_player player, int32_t type, int32_t slot, int32_t binding, double time)
{
    ages_cine_record r = {};
    r.player = player;
    r.type = type;
    r.slot = slot;
    r.binding = binding;
    r.tick = int32_t(floor(time));
    return r;
}

bool spawns(const Linked& l, const ages_cine_slot_desc& s)
{
    return s.track_type == AGES_CINE_TRACK_ACTIVATION && s.binding >= 0 &&
           (l.bindings[uint32_t(s.binding)].flags & AGES_CINE_BINDING_SPAWNABLE);
}

void step_player(Player& p, ages_cine_player id, const Linked& l, double dt, Sink& sink, bool commit)
{
    const BlobHead& head = *p.linked_asset->view.head;
    Next next = {p.time, p.rate, p.status, p.loops_left, p.loop_index, p.preview, 0};
    Segment segs[kMaxSegments];
    uint32_t seg_count = 0;
    bool finished = false;
    const bool stop = (p.pending & kPendingStop) != 0;

    if (!stop) {
        if ((p.pending & kPendingScrub) && p.move_from != p.time) {
            segs[seg_count++] = {p.move_from, p.time, false, false};
        }
        if (p.status == AGES_CINE_STATUS_PLAYING) {
            const double step = dt * ticks_per_second(head.tick_rate) * p.rate * dilation_at(l, p, p.time);
            if (finite_d(step)) finished = move(p, head, step, &next, segs, &seg_count);
        }
        if (finished) {
            next.status = AGES_CINE_STATUS_STOPPED;
            next.preview = p.finish == AGES_CINE_FINISH_HOLD ? 1u : 0u;
        }
    }

    // Which slots have a contribution at the new time.
    const uint32_t slots = l.slots.size();
    uint64_t now[kSlotWords] = {};
    uint64_t restore[kSlotWords] = {};
    if (!stop && (next.status != AGES_CINE_STATUS_STOPPED || next.preview)) {
        for (uint32_t s = 0; s < slots; ++s) {
            const SlotRange& r = l.ranges[s];
            for (uint32_t i = r.first; i < r.first + r.count; ++i) {
                const FlatSection& f = l.sections[l.slot_sections[i]];
                double local;
                float weight;
                if (!section_time(l, f, next.time, &local, &weight)) continue;
                ++next.active_sections;
                bit_set(now, s, true);
                if (f.section_desc().completion == AGES_CINE_COMPLETION_RESTORE) bit_set(restore, s, true);
            }
        }
    }

    const uint64_t* held = p.held.data();
    auto entering = [&](uint32_t s) { return bit_get(now, s) && !bit_get(held, s); };
    auto leaving = [&](uint32_t s) { return bit_get(held, s) && !bit_get(now, s); };
    auto visible = [&](uint32_t s) { return l.slots[s].track_type != AGES_CINE_TRACK_TIME_DILATION; };

    for (uint32_t s = 0; s < slots; ++s)
        if (entering(s) && spawns(l, l.slots[s]))
            sink.add(plain_record(id, AGES_CINE_RECORD_SPAWN, int32_t(s), l.slots[s].binding, next.time));
    for (uint32_t s = 0; s < slots; ++s)
        if (entering(s) && visible(s))
            sink.add(plain_record(id, AGES_CINE_RECORD_CAPTURE, int32_t(s), l.slots[s].binding, next.time));

    // Events and triggers, segment by segment so loops stay in play order.
    float direction = p.rate;
    for (uint32_t g = 0; g < seg_count; ++g) {
        Events events;
        events.forwards = segs[g].to > segs[g].from || (segs[g].to == segs[g].from && direction >= 0.0f);
        for (uint32_t i = 0; i < l.event_sections.size(); ++i) {
            const FlatSection& f = l.sections[l.event_sections[i]];
            if (f.section_desc().flags & AGES_CINE_SECTION_REPEATER) continue;
            Sweep sweep = {l, f, id, events};
            sweep.segment(segs[g]);
        }
        for (uint32_t i = 0; i < events.count; ++i) sink.add(events.list[i].record);
        if (segs[g].loops_after) {
            sink.add(plain_record(id, AGES_CINE_RECORD_LOOPED, -1, -1, next.time));
            if (p.loop_mode == AGES_CINE_LOOP_PINGPONG) direction = -direction;
        }
    }
    // Repeaters fire their first key on every advance that plays inside them.
    if (!stop && (p.status == AGES_CINE_STATUS_PLAYING || (p.pending & kPendingScrub))) {
        for (uint32_t i = 0; i < l.event_sections.size(); ++i) {
            const FlatSection& f = l.sections[l.event_sections[i]];
            const ages_cine_section_desc& s = f.section_desc();
            double local;
            float weight;
            if (!(s.flags & AGES_CINE_SECTION_REPEATER) || f.track_desc().type != AGES_CINE_TRACK_EVENT ||
                !section_time(l, f, next.time, &local, &weight))
                continue;
            const ages_cine_channel_desc& c = f.asset->view.channels[s.first_channel];
            if (!c.key_count) continue;
            const ages_cine_event_key& k = f.asset->view.event_keys[c.first_key];
            ages_cine_record r = plain_record(id, AGES_CINE_RECORD_EVENT, -1, f.binding, next.time);
            r.id = k.event_id;
            r.payload_int = k.payload_int;
            r.payload_float = k.payload_float;
            sink.add(r);
        }
    }

    for (uint32_t s = 0; s < slots; ++s)
        if (leaving(s) && visible(s))
            sink.add(plain_record(id, bit_get(p.restore.data(), s) ? AGES_CINE_RECORD_RESTORE : AGES_CINE_RECORD_RELEASE,
                                  int32_t(s), l.slots[s].binding, next.time));
    for (uint32_t s = 0; s < slots; ++s)
        if (leaving(s) && spawns(l, l.slots[s]))
            sink.add(plain_record(id, AGES_CINE_RECORD_DESPAWN, int32_t(s), l.slots[s].binding, next.time));
    if (finished) sink.add(plain_record(id, AGES_CINE_RECORD_FINISHED, -1, -1, next.time));

    if (!commit) return;
    for (uint32_t s = 0; s < slots; ++s)
        if (!bit_get(now, s)) bit_set(p.has_initial.data(), s, false);
    for (uint32_t w = 0; w < p.held.size(); ++w) {
        p.held[w] = now[w];
        p.restore[w] = restore[w];
    }
    p.time = next.time;
    p.rate = next.rate;
    p.status = next.status;
    p.loops_left = next.loops_left;
    p.loop_index = next.loop_index;
    p.preview = next.preview;
    p.active_sections = next.active_sections;
    p.pending = 0;
}

void playback_range(const Player& p, double* start, double* last)
{
    const BlobHead& head = *p.linked_asset->view.head;
    *start = head.start_tick;
    *last = double(head.end_tick) - 1.0;
}

}  // namespace

Player* find_player(const ages_plugin_ctx* ctx, ages_cine_player id)
{
    return ctx->players.valid(id.id) ? ctx->player_data[HandlePool::index(id.id)] : nullptr;
}

void destroy_player(ages_plugin_ctx* ctx, uint32_t index)
{
    Player* p = ctx->player_data[index];
    if (!p) return;
    if (p->linked_asset) --p->linked_asset->players;
    ctx->host.destroy(p);
    ctx->player_data[index] = nullptr;
}

const Linked* player_linked(ages_plugin_ctx* ctx, Player* p)
{
    Asset* asset = p->linked_asset ? p->linked_asset : find_asset(ctx, p->asset);
    if (!asset || ensure_linked(ctx, asset) != AGES_OK) return nullptr;
    const Linked* l = asset->linked;
    const uint32_t words = words_for(l->slots.size());
    if (p->held.size() != words || p->initial.size() != l->value_count) {
        // New player, or the asset changed under a loaded state: start clean.
        p->held.clear();
        p->restore.clear();
        p->has_initial.clear();
        p->initial.clear();
        if (!p->held.resize(words) || !p->restore.resize(words) || !p->has_initial.resize(words) ||
            !p->initial.resize(l->value_count))
            return nullptr;
    }
    if (!p->linked_asset) {
        p->linked_asset = asset;
        ++asset->players;
    }
    return l;
}

ages_result player_create(ages_plugin_ctx* ctx, const ages_cine_player_desc* desc, ages_cine_player* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != 1u) return AGES_ERR_VERSION;
    if (desc->finish < AGES_CINE_FINISH_RESTORE || desc->finish > AGES_CINE_FINISH_HOLD) return AGES_ERR_INVALID_ARG;
    Asset* asset = find_asset(ctx, desc->asset);
    if (!asset) return AGES_ERR_NOT_FOUND;
    const ages_result linked = ensure_linked(ctx, asset);
    if (linked != AGES_OK) return linked;
    if (ctx->players.size() >= AGES_CINE_MAX_PLAYERS) return AGES_ERR_STATE;

    const uint64_t id = ctx->players.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Player* p = nullptr;
    if (index < ctx->player_data.size() || ctx->player_data.resize(index + 1)) p = ctx->host.create<Player>(ctx->host);
    if (!p) {
        ctx->players.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    ctx->player_data[index] = p;
    p->asset = desc->asset;
    p->flags = desc->flags;
    p->finish = desc->finish;
    p->user_data = desc->user_data;
    p->time = asset->view.head->start_tick;
    if (!player_linked(ctx, p)) {
        destroy_player(ctx, index);
        ctx->players.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    out->id = id;
    return AGES_OK;
}

ages_result player_destroy(ages_plugin_ctx* ctx, ages_cine_player player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!find_player(ctx, player)) return AGES_ERR_INVALID_HANDLE;
    destroy_player(ctx, HandlePool::index(player.id));
    ctx->players.free(player.id);
    return AGES_OK;
}

ages_result player_play(ages_plugin_ctx* ctx, ages_cine_player player, const ages_cine_play_params* params)
{
    if (!ctx || !params || params->size < sizeof(*params)) return AGES_ERR_INVALID_ARG;
    if (params->version != 1u) return AGES_ERR_VERSION;
    if (!finite_d(params->rate) || params->loop_mode < AGES_CINE_LOOP_NONE ||
        params->loop_mode > AGES_CINE_LOOP_PINGPONG || params->loop_count < -1)
        return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!player_linked(ctx, p)) return AGES_ERR_STATE;
    p->rate = params->rate;
    p->loop_mode = params->loop_mode;
    p->loops_left = params->loop_count;
    if (p->status == AGES_CINE_STATUS_STOPPED) {
        double start, last;
        playback_range(*p, &start, &last);
        const bool at_end = p->rate >= 0.0f ? p->time >= last : p->time <= start;
        if (!p->preview || at_end) {
            p->time = p->rate >= 0.0f ? start : last;
            p->pending |= kPendingStart;
        }
        p->loop_index = 0;
    }
    p->status = AGES_CINE_STATUS_PLAYING;
    p->preview = 0;
    p->pending &= ~kPendingStop;
    return AGES_OK;
}

ages_result player_pause(ages_plugin_ctx* ctx, ages_cine_player player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (p->status == AGES_CINE_STATUS_PLAYING) p->status = AGES_CINE_STATUS_PAUSED;
    return AGES_OK;
}

ages_result player_stop(ages_plugin_ctx* ctx, ages_cine_player player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    p->status = AGES_CINE_STATUS_STOPPED;
    p->preview = 0;
    p->pending = kPendingStop;
    return AGES_OK;
}

ages_result player_set_time(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_time time, int32_t mode)
{
    if (!ctx || !finite_d(time.subframe) || mode < AGES_CINE_SET_JUMP || mode > AGES_CINE_SET_SCRUB)
        return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (!player_linked(ctx, p)) return AGES_ERR_STATE;
    double start, last;
    playback_range(*p, &start, &last);
    double t = double(time.tick) + time.subframe;
    t = t < start ? start : t > last ? last : t;
    if (!(p->pending & kPendingMove)) p->move_from = p->time;
    p->time = t;
    p->pending = (p->pending | kPendingMove) & ~(kPendingStop | kPendingStart | kPendingScrub);
    if (mode == AGES_CINE_SET_SCRUB && (p->flags & AGES_CINE_PLAYER_EVENTS_ON_SCRUB)) p->pending |= kPendingScrub;
    if (p->status == AGES_CINE_STATUS_STOPPED) p->preview = 1;
    return AGES_OK;
}

ages_result player_set_initial(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot, const double* values,
                               uint32_t count)
{
    if (!ctx || (count && !values)) return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const Linked* l = player_linked(ctx, p);
    if (!l || slot >= l->slots.size()) return AGES_ERR_INVALID_ARG;
    const ages_cine_slot_desc& s = l->slots[slot];
    if (count != s.component_count) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite_d(values[i])) return AGES_ERR_INVALID_ARG;
    if (!bit_get(p->held.data(), slot)) return AGES_ERR_STATE;
    if (count) memcpy(p->initial.data() + s.value_offset, values, count * sizeof(double));
    bit_set(p->has_initial.data(), slot, true);
    return AGES_OK;
}

ages_result player_get_initial(ages_plugin_ctx* ctx, ages_cine_player player, uint32_t slot, double* out_values,
                               uint32_t count)
{
    if (!ctx || (count && !out_values)) return AGES_ERR_INVALID_ARG;
    Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const Linked* l = player_linked(ctx, p);
    if (!l || slot >= l->slots.size()) return AGES_ERR_INVALID_ARG;
    const ages_cine_slot_desc& s = l->slots[slot];
    if (!bit_get(p->has_initial.data(), slot)) return AGES_ERR_NOT_FOUND;
    if (count < s.component_count) return AGES_ERR_BUFFER_TOO_SMALL;
    if (s.component_count)
        memcpy(out_values, p->initial.data() + s.value_offset, s.component_count * sizeof(double));
    return AGES_OK;
}

ages_result advance(ages_plugin_ctx* ctx, double dt_seconds, ages_cine_record* out, uint32_t capacity,
                    uint32_t* out_count)
{
    if (!ctx || !out_count || !finite_d(dt_seconds) || dt_seconds < 0.0) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    Sink count = {nullptr, 0};
    Sink write = {out, 0};
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t i = 0; i < ctx->players.size(); ++i) {
            Player* p = ctx->player_data[ctx->players.index_at(i)];
            const Linked* l = player_linked(ctx, p);
            if (!l) continue;  // its asset is not registered (yet)
            const ages_cine_player id = {ctx->players.id_at(i)};
            step_player(*p, id, *l, dt_seconds, pass ? write : count, pass != 0);
        }
        if (!pass) {
            *out_count = count.count;
            if (count.count > capacity || (count.count && !out)) return AGES_ERR_BUFFER_TOO_SMALL;
        }
    }
    *out_count = write.count;
    return AGES_OK;
}

ages_result player_info(ages_plugin_ctx* ctx, ages_cine_player player, ages_cine_player_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    if (out->version != 1u) return AGES_ERR_VERSION;
    const Player* p = find_player(ctx, player);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    ages_cine_player_info info = {};
    info.size = sizeof(info);
    info.version = 1u;
    info.asset = p->asset;
    info.time.tick = int32_t(floor(p->time));
    info.time.subframe = float(p->time - floor(p->time));
    info.rate = p->rate;
    info.status = p->status;
    info.loop_mode = p->loop_mode;
    info.loop_index = p->loop_index;
    info.active_sections = p->active_sections;
    info.flags = p->flags;
    *out = info;
    return AGES_OK;
}

}  // namespace cine
}  // namespace ages
