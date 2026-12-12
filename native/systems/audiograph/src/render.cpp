// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// render_range: the audio-thread side (DESIGN sections 6.2 and 7.2). No allocation,
// lock, host call or static mutable data anywhere below.
#include <math.h>
#include <string.h>

#include "epic/dsp/channel_map.hpp"
#include "epic/graph/fade.hpp"
#include "epic/graph/render_loop.hpp"
#include "epic/graph/variable_ops.hpp"
#include "src/context.hpp"
#include "src/fp_mode.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

struct Accumulator {
    float peak = 0.0f;
    float sum = 0.0f; // of squares
    uint32_t count = 0;
    void add(float x)
    {
        const float a = fabsf(x);
        if (a > peak) peak = a;
        sum += x * x;
        ++count;
    }
    uint64_t bits() const
    {
        const float rms = count ? sqrtf(sum / (float)count) : 0.0f;
        uint32_t lo, hi;
        memcpy(&lo, &peak, 4);
        memcpy(&hi, &rms, 4);
        return (uint64_t)lo | ((uint64_t)hi << 32);
    }
};

// One item's slice of the event array.
struct EventSink {
    ages_ag_event* events;
    uint32_t capacity;
    uint32_t count = 0;
    bool overflow = false;
    void add(int32_t kind, uint32_t index, uint32_t frame, int32_t type, uint64_t bits)
    {
        if (!capacity) return;
        if (count >= capacity) {
            overflow = true;
            return;
        }
        events[count++] = ages_ag_event{kind, index, frame, type, bits};
    }
};

// A scalar slot as event bits.
uint64_t scalar_bits(const uint8_t* slot, int32_t type)
{
    uint64_t v = 0;
    memcpy(&v, slot, type == AGES_AG_TYPE_TIME || type == AGES_AG_TYPE_BUFFER ? 8 : 4);
    return v;
}

// The node output a probe watches, or AGES_AG_NONE.
uint32_t probe_slot(const Arena& a, const Probe& p)
{
    if (!p.uid) return AGES_AG_NONE;
    for (uint32_t n = 0; n < a.plan->nodes.size(); ++n) {
        const PlanNode& node = a.plan->nodes[n];
        if (node.uid != p.uid) continue;
        const uint32_t outputs = node.var_role == kVarSet ? 0 : node.op->output_count;
        return p.output < outputs ? a.plan->output_slots[node.first_output + p.output] : AGES_AG_NONE;
    }
    return AGES_AG_NONE;
}

struct Renderer {
    InstanceSlot& slot;
    Arena* a;
    ages_ag_render_item& item;
    EventSink& events;
    uint32_t call_frames;

    float gains[dsp::kMaxChannelMapGains] = {};
    uint32_t graph_channels = 0xFFFFFFFFu; // the gains are for this many
    Accumulator meters[AGES_AG_MAX_CHANNELS] = {};
    Accumulator probes[AGES_AG_MAX_PROBES] = {};
    uint32_t probe_triggers[AGES_AG_MAX_PROBES] = {};
    bool computed_block = false;

    int32_t& position() { return a->core->overflow_pos; }
    int32_t block_frames() { return a->settings.block_frames; }
    int32_t valid_frames() { return a->core->overflow_valid; }

    // Apply every command due in the block starting at block_start. A finished
    // instance only runs again after RESET.
    void apply_commands()
    {
        CoreState& c = *a->core;
        const Plan& plan = *a->plan;
        arena_drain_ring(*a);
        const uint64_t end = c.block_start + (uint64_t)a->settings.block_frames;
        uint32_t done = 0;
        for (; done < c.pending_count && a->pending[done].at_frame < end; ++done) {
            const Command& cmd = a->pending[done];
            switch (cmd.kind) {
            case AGES_AG_CMD_SET: {
                const uint32_t s = plan.graph_input_slots[cmd.index];
                slot_init(a->slot_ptr[s], cmd.type, 0, a->settings.block_frames, cmd.bits);
                break;
            }
            case AGES_AG_CMD_TRIGGER: {
                if (c.status == AGES_AG_STATUS_FINISHED) break;
                const uint32_t s = plan.graph_input_slots[cmd.index];
                const int32_t frame = cmd.at_frame > c.block_start ? (int32_t)(cmd.at_frame - c.block_start) : 0;
                reinterpret_cast<Trigger*>(a->slot_ptr[s])->trigger_frame(frame);
                break;
            }
            case AGES_AG_CMD_RESET:
                arena_reset(*a, (slot.desc.flags & AGES_AG_INSTANCE_PLAY) != 0);
                c.status = AGES_AG_STATUS_PLAYING;
                break;
            case AGES_AG_CMD_PROBE:
                c.probes[cmd.index] = Probe{cmd.bits, (uint32_t)cmd.type, 0};
                break;
            default: break;
            }
        }
        for (uint32_t i = done; i < c.pending_count; ++i) a->pending[i - done] = a->pending[i];
        c.pending_count -= done;
    }

    // DESIGN section 6.2: commands, execute, outputs, interleave, post execute.
    void next()
    {
        a->core->event_count = 0; // the previous block's events have all been served
        a = arena_switch(slot, a); // live update
        CoreState& c = *a->core;
        const Plan& plan = *a->plan;
        const int32_t bf = a->settings.block_frames;
        const uint32_t channels = plan.channels;
        apply_commands();
        if (c.dropped) {
            arena_add_event(*a, AGES_AG_EVENT_DROPPED, c.dropped, 0, AGES_AG_TYPE_NONE, 0);
            c.dropped = 0;
        }
        c.overflow_pos = 0;

        if (c.status == AGES_AG_STATUS_FINISHED) {
            memset(a->overflow, 0, sizeof(float) * (size_t)bf * channels);
            c.overflow_valid = 0;
            c.block_start += (uint64_t)bf;
            return;
        }

        for (uint32_t o = 0; o < plan.order.size(); ++o) {
            const uint32_t n = plan.order[o];
            const OpContext ctx = arena_context(*a, n);
            plan.nodes[n].op->execute(ctx);
            if (a->fade[n]) {
                arena_add_event(*a, AGES_AG_EVENT_NODE_RESET, n, 0, AGES_AG_TYPE_NONE, 0);
                const OpDesc& op = *plan.nodes[n].op;
                if (plan.nodes[n].var_role == kVarNone)
                    for (uint32_t k = 0; k < op.output_count; ++k)
                        if (op.outputs[k].type == AGES_AG_TYPE_AUDIO)
                            fade_in(static_cast<float*>(ctx.outputs[k]), bf);
                a->fade[n] = 0;
            }
        }
        computed_block = true;

        // The finished trigger sets where the real audio ends.
        int32_t valid = bf;
        bool finished = false;
        if (plan.finished_output != AGES_AG_NONE) {
            const Trigger* t = reinterpret_cast<const Trigger*>(a->slot_ptr[plan.graph_output_slots[plan.finished_output]]);
            if (t->num_triggered_in_block() > 0) {
                finished = true;
                valid = t->first();
                arena_add_event(*a, AGES_AG_EVENT_FINISHED, 0, (uint32_t)valid, AGES_AG_TYPE_NONE, 0);
            }
        }

        for (uint32_t i = 0; i < plan.view.header->output_count; ++i) {
            const ages_ag_output_def& d = plan.view.outputs[i];
            const uint8_t* value = a->slot_ptr[plan.graph_output_slots[i]];
            if (d.type == AGES_AG_TYPE_TRIGGER) {
                const Trigger* t = reinterpret_cast<const Trigger*>(value);
                for (int32_t k = 0; k < t->num_triggered_in_block(); ++k)
                    if (!finished || (*t)[k] <= valid)
                        arena_add_event(*a, AGES_AG_EVENT_TRIGGER, i, (uint32_t)(*t)[k], AGES_AG_TYPE_NONE, 0);
            } else if (d.flags & AGES_AG_VERTEX_WATCH) {
                const uint64_t bits = scalar_bits(value, d.type);
                if (!a->watch_has[i] || a->watch_last[i] != bits) {
                    a->watch_has[i] = 1;
                    a->watch_last[i] = bits;
                    arena_add_event(*a, AGES_AG_EVENT_VALUE, i, (uint32_t)(bf - 1), d.type, bits);
                }
            }
        }

        for (uint32_t p = 0; p < AGES_AG_MAX_PROBES; ++p) {
            const uint32_t s = probe_slot(*a, c.probes[p]);
            if (s == AGES_AG_NONE) continue;
            const int32_t type = plan.slots[s].type;
            if (type == AGES_AG_TYPE_AUDIO) {
                const float* x = reinterpret_cast<const float*>(a->slot_ptr[s]);
                for (int32_t i = 0; i < bf; ++i) probes[p].add(x[i]);
            } else if (type == AGES_AG_TYPE_TRIGGER) {
                probe_triggers[p] +=
                    (uint32_t)reinterpret_cast<const Trigger*>(a->slot_ptr[s])->num_triggered_in_block();
            }
        }

        // Interleave the graph's channels; silence from the finished frame on.
        for (uint32_t ch = 0; ch < channels; ++ch) {
            const float* x =
                reinterpret_cast<const float*>(a->slot_ptr[plan.graph_output_slots[plan.channel_output[ch]]]);
            for (int32_t i = 0; i < bf; ++i) a->overflow[(uint32_t)i * channels + ch] = i < valid ? x[i] : 0.0f;
        }

        for (uint32_t o = plan.order.size(); o-- > 0;) {
            const uint32_t n = plan.order[o];
            if (plan.nodes[n].op->post_execute) plan.nodes[n].op->post_execute(arena_context(*a, n));
        }
        for (uint32_t i = 0; i < plan.owned_triggers.size(); ++i)
            reinterpret_cast<Trigger*>(a->slot_ptr[plan.owned_triggers[i]])->advance_block();

        c.overflow_valid = valid;
        c.block_start += (uint64_t)bf;
        if (finished) c.status = AGES_AG_STATUS_FINISHED;
    }

    // Convert frames [from, from + count) of the block to the item's channels.
    void serve(int32_t from, int32_t count, uint32_t at)
    {
        const uint32_t in = a->plan->channels, out_n = item.out_channels;
        for (uint32_t e = 0; e < a->core->event_count; ++e) {
            const ages_ag_event& ev = a->events[e];
            if (ev.kind == AGES_AG_EVENT_VALUE && !(item.flags & AGES_AG_RENDER_VALUES)) continue;
            if (ev.frame >= (uint32_t)from && ev.frame < (uint32_t)(from + count))
                events.add(ev.kind, ev.index, at + (ev.frame - (uint32_t)from), ev.type, ev.bits);
        }
        const bool matrix = in != out_n && in > 0 && (out_n == 1 || out_n == 2 || out_n == 4 || out_n == 6 || out_n == 8);
        if (matrix && graph_channels != in) {
            const dsp::ChannelMapParams params = {(int32_t)in, (int32_t)out_n, dsp::ChannelMapOrder::OutputMajorOrder,
                                                  dsp::MonoUpmixMethod::EqualPower, false};
            dsp::create_2d_channel_map(params, gains);
            graph_channels = in;
        }
        const bool mix = (item.flags & AGES_AG_RENDER_MIX) != 0;
        const bool meter = (item.flags & AGES_AG_RENDER_METER) != 0;
        if (!matrix && !meter && in == out_n) {
            // Same layout, no meters: one contiguous copy or add (the loop below, unrolled).
            const float* src = a->overflow + (uint32_t)from * in;
            float* dst = item.out + (uint64_t)at * out_n;
            const uint32_t n = (uint32_t)count * out_n;
            if (mix)
                for (uint32_t k = 0; k < n; ++k) dst[k] = dst[k] + src[k];
            else
                for (uint32_t k = 0; k < n; ++k) dst[k] = src[k];
            return;
        }
        for (int32_t i = 0; i < count; ++i) {
            const float* src = a->overflow + (uint32_t)(from + i) * in;
            float* dst = item.out + (uint64_t)(at + (uint32_t)i) * out_n;
            for (uint32_t o = 0; o < out_n; ++o) {
                float x = 0.0f;
                if (matrix)
                    for (uint32_t c = 0; c < in; ++c) x += src[c] * gains[c * out_n + o];
                else if (o < in)
                    x = src[o];
                if (meter) meters[o].add(x);
                dst[o] = mix ? dst[o] + x : x;
            }
        }
    }

    // Per-call events: meters and probes.
    void finish_call()
    {
        const uint32_t last = call_frames - 1;
        if (item.flags & AGES_AG_RENDER_METER)
            for (uint32_t o = 0; o < item.out_channels; ++o)
                events.add(AGES_AG_EVENT_METER, o, last, AGES_AG_TYPE_NONE, meters[o].bits());
        if (!computed_block) return;
        for (uint32_t p = 0; p < AGES_AG_MAX_PROBES; ++p) {
            const uint32_t s = probe_slot(*a, a->core->probes[p]);
            if (s == AGES_AG_NONE) continue;
            const int32_t type = a->plan->slots[s].type;
            if (type == AGES_AG_TYPE_AUDIO)
                events.add(AGES_AG_EVENT_PROBE, p, last, type, probes[p].bits());
            else if (type == AGES_AG_TYPE_TRIGGER)
                events.add(AGES_AG_EVENT_PROBE, p, last, AGES_AG_TYPE_INT32, probe_triggers[p]);
            else if (!type_is_array(type))
                events.add(AGES_AG_EVENT_PROBE, p, last, type, scalar_bits(a->slot_ptr[s], type));
        }
    }
};

void render_item(ages_plugin_ctx& ctx, ages_ag_render_item& item, ages_ag_event* events, uint32_t events_per_item,
                 uint32_t frames)
{
    item.event_count = 0;
    item.frames_written = 0;
    if (!item.out || item.out_channels < 1 || item.out_channels > AGES_AG_MAX_CHANNELS) {
        item.status = AGES_ERR_INVALID_ARG;
        return;
    }
    const uint32_t index = (uint32_t)item.instance.id - 1u;
    InstanceSlot* slot = index < AGES_AG_MAX_INSTANCES ? &ctx.instances[index] : nullptr;
    if (!slot || !item.instance.id || __atomic_load_n(&slot->id, __ATOMIC_ACQUIRE) != item.instance.id) {
        item.status = AGES_ERR_INVALID_HANDLE;
        if (!(item.flags & AGES_AG_RENDER_MIX))
            memset(item.out, 0, sizeof(float) * (size_t)frames * item.out_channels);
        return;
    }
    EventSink sink{events, events ? events_per_item : 0};
    Renderer r{*slot, __atomic_load_n(&slot->active, __ATOMIC_ACQUIRE), item, sink, frames};
    item.frames_written = generate(r, frames);
    r.finish_call();

    CoreState& c = *r.a->core;
    c.frames_rendered += frames;
    // Finished once the host has been given the last real frame.
    const int32_t status = c.status == AGES_AG_STATUS_FINISHED && c.overflow_pos >= c.overflow_valid
                               ? AGES_AG_STATUS_FINISHED
                               : AGES_AG_STATUS_PLAYING;
    item.status = status;
    item.event_count = sink.overflow ? sink.capacity + 1 : sink.count;
    __atomic_store_n(&slot->frames_rendered, c.frames_rendered, __ATOMIC_RELAXED);
    __atomic_store_n(&slot->status, status, __ATOMIC_RELAXED);
}

} // namespace

ages_result AGES_CALL render_range(ages_plugin_ctx* ctx, const ages_ag_render_packet* packet, uint32_t begin,
                                   uint32_t end)
{
    if (!ctx || !packet || packet->size < sizeof(ages_ag_render_packet) || packet->version < 1 || packet->flags ||
        !packet->frames || begin > end || end > packet->item_count || (end > begin && !packet->items))
        return AGES_ERR_INVALID_ARG;
    const RenderFpMode fp_mode;
    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_ag_render_item& item = packet->items[i];
        ages_ag_event* events = packet->events ? packet->events + (uint64_t)i * packet->events_per_item : nullptr;
        render_item(*ctx, item, events, packet->events_per_item, packet->frames);
        if (item.status < 0 && first == AGES_OK) first = item.status;
    }
    return first;
}

} // namespace ag
} // namespace ages
