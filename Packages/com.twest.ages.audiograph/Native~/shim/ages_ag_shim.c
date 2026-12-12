/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * The permanent audio shim (see ages_ag_shim.h). Rules:
 *  - The audio side allocates nothing, takes no lock and makes no system call.
 *  - The control side publishes and retires voices with sequentially consistent
 *    flags: a voice (or the library) is only freed (or replaced) after the audio
 *    side is seen to be outside it. That is the acknowledgement; it works whether
 *    or not any callback is running.
 *  - A fence never re-renders: the library renders ahead into each voice's ring,
 *    so the audio before, during and after a swap is one unbroken sequence.
 */
#ifndef _WIN32
#  define _POSIX_C_SOURCE 200809L
#endif
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#else
#  include <sched.h>
#  include <time.h>
#endif

#include "ages_ag_shim.h"

#define VOICE_FREE     0
#define VOICE_ACTIVE   1
#define VOICE_REMOVING 2

#define VOICE_EVENTS 32u
#define BATCH_ITEMS  32u
#define BATCH_EVENTS 16u
#define QUEUE_SIZE   4096u /* power of two */

typedef struct voice {
    /* shared */
    atomic_int state;
    atomic_uint users;
    atomic_int busy;              /* one audio thread at a time */
    atomic_int bus;
    atomic_uint gain_bits;
    atomic_int status;
    _Atomic uint64_t frames_out;
    atomic_uint prerolled;        /* fence epoch the ring was filled for */
    /* written by control before the voice is published */
    atomic_uint gen;
    ages_ag_instance instance;
    uint32_t rate, channels, max_frames, cap, render_flags;
    float* ring;                  /* cap * channels */
    float* scratch;               /* max_frames * channels */
    /* audio side only */
    uint32_t head, count;         /* ring read position and fill, in frames */
    uint64_t rendered;            /* frames asked of the library */
    float gain_now;
    int faded;
    int finished;
    int finish_pending;
    uint64_t finish_frame;
    uint32_t gap_epoch, gap_frames;
} voice;

typedef struct event_cell {
    _Atomic uint64_t seq;         /* stored as (sequence - index), so zero is a valid start */
    ages_ag_shim_event ev;
} event_cell;

static struct {
    atomic_int fence;
    atomic_uint in_flight;
    atomic_uint epoch;
    atomic_uint reserve_request;
    atomic_uint gap_max;
    _Atomic(const ages_ag_api*) api;
    _Atomic(ages_plugin_ctx*) ctx;
    voice voices[AGES_AG_SHIM_MAX_VOICES];
    atomic_uint voice_high;       /* slots [0, voice_high) may be in use */

    event_cell queue[QUEUE_SIZE];
    _Atomic uint64_t enqueue_pos;
    uint64_t dequeue_pos;         /* single consumer: the control thread */

    atomic_uint events_dropped, render_errors;
    _Atomic uint64_t callbacks, frames, ns_last, ns_max, ns_total, underruns, underrun_frames;
} g;

/* ---- platform --------------------------------------------------------------- */

static uint64_t now_ns(void)
{
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
#endif
}

static void pause_control(void)
{
#ifdef _WIN32
    Sleep(0);
#else
    sched_yield();
#endif
}

/* ---- events ----------------------------------------------------------------- */

static void push_event(int32_t voice_id, int32_t kind, uint32_t index, int32_t type, uint64_t frame, uint64_t bits)
{
    uint64_t pos = atomic_load_explicit(&g.enqueue_pos, memory_order_relaxed);
    for (;;) {
        const uint64_t at = pos & (QUEUE_SIZE - 1u);
        event_cell* c = &g.queue[at];
        const uint64_t seq = atomic_load_explicit(&c->seq, memory_order_acquire) + at;
        const int64_t diff = (int64_t)(seq - pos);
        if (diff == 0) {
            if (atomic_compare_exchange_weak_explicit(&g.enqueue_pos, &pos, pos + 1, memory_order_relaxed,
                                                      memory_order_relaxed)) {
                c->ev.voice = voice_id;
                c->ev.kind = kind;
                c->ev.index = index;
                c->ev.type = type;
                c->ev.frame = frame;
                c->ev.bits = bits;
                atomic_store_explicit(&c->seq, pos + 1 - at, memory_order_release);
                return;
            }
        } else if (diff < 0) {
            atomic_fetch_add_explicit(&g.events_dropped, 1, memory_order_relaxed);
            return;
        } else {
            pos = atomic_load_explicit(&g.enqueue_pos, memory_order_relaxed);
        }
    }
}

uint32_t ages_ag_shim_drain_events(ages_ag_shim_event* out, uint32_t max)
{
    uint32_t n = 0;
    while (out && n < max) {
        const uint64_t pos = g.dequeue_pos;
        const uint64_t at = pos & (QUEUE_SIZE - 1u);
        event_cell* c = &g.queue[at];
        const uint64_t seq = atomic_load_explicit(&c->seq, memory_order_acquire) + at;
        if (seq != pos + 1) break;
        out[n++] = c->ev;
        atomic_store_explicit(&c->seq, pos + QUEUE_SIZE - at, memory_order_release);
        g.dequeue_pos = pos + 1;
    }
    return n;
}

/* ---- audio: entry ----------------------------------------------------------- */

/* The state this callback runs in. Unless FENCED, the caller counts as inside the library. */
static int audio_enter(void)
{
    atomic_fetch_add(&g.in_flight, 1);
    const int state = atomic_load(&g.fence);
    if (state == AGES_AG_SHIM_FENCED) atomic_fetch_sub(&g.in_flight, 1);
    return state;
}

static void audio_leave(int state)
{
    if (state != AGES_AG_SHIM_FENCED) atomic_fetch_sub(&g.in_flight, 1);
}

static voice* voice_acquire(int32_t id)
{
    const uint32_t slot = ((uint32_t)id & 0xFFFFu) - 1u;
    if (id <= 0 || slot >= AGES_AG_SHIM_MAX_VOICES) return NULL;
    voice* v = &g.voices[slot];
    atomic_fetch_add(&v->users, 1);
    if (atomic_load(&v->state) == VOICE_ACTIVE && atomic_load(&v->gen) == (uint32_t)id >> 16 &&
        !atomic_exchange(&v->busy, 1))
        return v;
    atomic_fetch_sub(&v->users, 1);
    return NULL;
}

static void voice_release(voice* v)
{
    atomic_store(&v->busy, 0);
    atomic_fetch_sub(&v->users, 1);
}

static int32_t voice_id(voice* v) { return (int32_t)((atomic_load(&v->gen) << 16) | (uint32_t)(v - g.voices + 1)); }

/* ---- audio: rendering ------------------------------------------------------- */

/* What one library item produced. `ahead` keeps FINISHED back until the ring is drained. */
static void take_item(voice* v, const ages_ag_render_item* item, const ages_ag_event* events, uint32_t cap,
                      uint64_t base, int ahead)
{
    if (item->status < 0) {
        atomic_fetch_add_explicit(&g.render_errors, 1, memory_order_relaxed);
        return;
    }
    const uint32_t n = item->event_count < cap ? item->event_count : cap;
    if (item->event_count > cap) atomic_fetch_add_explicit(&g.events_dropped, 1, memory_order_relaxed);
    for (uint32_t i = 0; i < n; ++i) {
        const ages_ag_event* e = &events[i];
        if (e->kind == AGES_AG_EVENT_FINISHED && ahead) {
            v->finish_pending = 1;
            v->finish_frame = base + e->frame;
        } else {
            push_event(voice_id(v), e->kind, e->index, e->type, base + e->frame, e->bits);
        }
    }
    if (item->status == AGES_AG_STATUS_FINISHED) v->finished = 1;
}

/* The next `frames` library frames of the voice, written (not mixed) to out. */
static void library_render(voice* v, float* out, uint32_t frames, int ahead)
{
    const ages_ag_api* api = atomic_load_explicit(&g.api, memory_order_acquire);
    ages_plugin_ctx* ctx = atomic_load_explicit(&g.ctx, memory_order_acquire);
    if (!api) {
        memset(out, 0, (size_t)frames * v->channels * sizeof *out);
        return;
    }
    ages_ag_event events[VOICE_EVENTS];
    ages_ag_render_item item;
    memset(&item, 0, sizeof item);
    item.instance = v->instance;
    item.out = out;
    item.out_channels = v->channels;
    item.flags = v->render_flags;
    ages_ag_render_packet packet;
    memset(&packet, 0, sizeof packet);
    packet.size = (uint32_t)sizeof packet;
    packet.version = AGES_AG_RENDER_PACKET_VERSION;
    packet.items = &item;
    packet.events = events;
    packet.item_count = 1;
    packet.frames = frames;
    packet.events_per_item = VOICE_EVENTS;
    const ages_result r = api->render_range(ctx, &packet, 0, 1);
    if (r < 0 && item.status >= 0) item.status = r;
    if (item.status < 0) memset(out, 0, (size_t)frames * v->channels * sizeof *out);
    take_item(v, &item, events, VOICE_EVENTS, v->rendered, ahead);
    v->rendered += frames;
}

static void fade_out_tail(float* out, uint32_t frames, uint32_t channels)
{
    const uint32_t n = frames < AGES_AG_SHIM_FADE_FRAMES ? frames : AGES_AG_SHIM_FADE_FRAMES;
    float* p = out + (size_t)(frames - n) * channels;
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t c = 0; c < channels; ++c) p[i * channels + c] *= (float)(n - 1 - i) / (float)n;
}

static void fade_in_head(float* out, uint32_t frames, uint32_t channels)
{
    const uint32_t n = frames < AGES_AG_SHIM_FADE_FRAMES ? frames : AGES_AG_SHIM_FADE_FRAMES;
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t c = 0; c < channels; ++c) out[i * channels + c] *= (float)i / (float)n;
}

static void count_gap(voice* v, uint32_t gap)
{
    const uint32_t epoch = atomic_load(&g.epoch);
    if (v->gap_epoch != epoch) {
        v->gap_epoch = epoch;
        v->gap_frames = 0;
    }
    v->gap_frames += gap;
    unsigned int seen = atomic_load(&g.gap_max);
    while (v->gap_frames > seen && !atomic_compare_exchange_weak(&g.gap_max, &seen, v->gap_frames)) {
    }
    atomic_fetch_add_explicit(&g.underruns, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&g.underrun_frames, gap, memory_order_relaxed);
}

/* Bookkeeping once `frames` have left the shim. */
static void voice_served(voice* v, uint32_t frames)
{
    atomic_fetch_add_explicit(&v->frames_out, frames, memory_order_relaxed);
    atomic_fetch_add_explicit(&g.frames, frames, memory_order_relaxed);
    if (v->count) return;
    if (v->finish_pending) {
        v->finish_pending = 0;
        push_event(voice_id(v), AGES_AG_EVENT_FINISHED, 0, AGES_AG_TYPE_NONE, v->finish_frame, 0);
    }
    if (v->finished) atomic_store(&v->status, AGES_AG_STATUS_FINISHED);
}

/* out = the voice's next `frames` (<= max_frames) frames, in `state`. */
static void voice_pull(voice* v, float* out, uint32_t frames, int state)
{
    const uint32_t ch = v->channels;
    if (state == AGES_AG_SHIM_PREROLL) {
        /* Keep a whole number of callbacks in reserve, so that the last one a
         * long fence can serve is a full callback with room for the fade. */
        const uint32_t reserve = atomic_load(&g.reserve_request);
        uint32_t ahead = (reserve + frames - 1u) / frames * frames;
        const uint32_t most = (v->cap - frames) / frames * frames;
        if (ahead > most) ahead = most;
        while (v->count < frames + ahead) {
            const uint32_t tail = (v->head + v->count) % v->cap;
            uint32_t n = frames + ahead - v->count;
            if (n > v->cap - tail) n = v->cap - tail;
            library_render(v, v->ring + (size_t)tail * ch, n, 1);
            v->count += n;
        }
        atomic_store(&v->prerolled, atomic_load(&g.epoch));
    }

    uint32_t done = 0;
    while (done < frames && v->count) {
        uint32_t n = frames - done;
        if (n > v->count) n = v->count;
        if (n > v->cap - v->head) n = v->cap - v->head;
        memcpy(out + (size_t)done * ch, v->ring + (size_t)v->head * ch, (size_t)n * ch * sizeof *out);
        v->head = (v->head + n) % v->cap;
        v->count -= n;
        done += n;
    }

    if (state == AGES_AG_SHIM_FENCED) {
        if (!v->count) { /* the reserve ends here: fade it out, then silence */
            if (done && !v->faded) fade_out_tail(out, done, ch);
            v->faded = 1;
            if (done < frames) {
                memset(out + (size_t)done * ch, 0, (size_t)(frames - done) * ch * sizeof *out);
                count_gap(v, frames - done);
            }
        }
    } else {
        if (done < frames) library_render(v, out + (size_t)done * ch, frames - done, 0);
        if (v->faded) {
            fade_in_head(out, frames, ch);
            v->faded = 0;
        }
    }
    voice_served(v, frames);
}

static float voice_gain(voice* v)
{
    const unsigned int bits = atomic_load_explicit(&v->gain_bits, memory_order_relaxed);
    float gain;
    memcpy(&gain, &bits, sizeof gain);
    return gain;
}

#define OUT_MULTIPLY 0
#define OUT_WRITE    1
#define OUT_ADD      2

/* Pull `frames` through the scratch buffer into data (data_channels may differ). */
static void voice_emit(voice* v, float* data, uint32_t frames, uint32_t data_channels, int state, int op)
{
    const uint32_t ch = v->channels;
    const float target = voice_gain(v);
    const float step = (target - v->gain_now) / (float)frames;
    float gain = v->gain_now;
    for (uint32_t at = 0; at < frames;) {
        const uint32_t n = frames - at < v->max_frames ? frames - at : v->max_frames;
        voice_pull(v, v->scratch, n, state);
        float* d = data + (size_t)at * data_channels;
        for (uint32_t i = 0; i < n; ++i) {
            gain += step;
            const float* s = v->scratch + (size_t)i * ch;
            for (uint32_t c = 0; c < data_channels; ++c) {
                const float x = c < ch ? s[c] * gain : 0.0f;
                float* p = &d[i * data_channels + c];
                if (op == OUT_MULTIPLY) *p *= x;
                else if (op == OUT_WRITE) *p = x;
                else *p += x;
            }
        }
        at += n;
    }
    v->gain_now = target;
}

static void count_callback(uint64_t start)
{
    const uint64_t ns = now_ns() - start;
    atomic_fetch_add_explicit(&g.callbacks, 1, memory_order_relaxed);
    atomic_store_explicit(&g.ns_last, ns, memory_order_relaxed);
    atomic_fetch_add_explicit(&g.ns_total, ns, memory_order_relaxed);
    if (ns > atomic_load_explicit(&g.ns_max, memory_order_relaxed))
        atomic_store_explicit(&g.ns_max, ns, memory_order_relaxed);
}

static int32_t render_one(int32_t id, float* data, int32_t frames, int32_t channels, int op)
{
    if (!data || frames <= 0 || channels <= 0 || channels > (int32_t)AGES_AG_MAX_CHANNELS) return AGES_ERR_INVALID_ARG;
    voice* v = voice_acquire(id);
    if (!v) {
        memset(data, 0, (size_t)frames * (size_t)channels * sizeof *data);
        return AGES_ERR_INVALID_HANDLE;
    }
    const uint64_t start = now_ns();
    const int state = audio_enter();
    voice_emit(v, data, (uint32_t)frames, (uint32_t)channels, state, op);
    audio_leave(state);
    voice_release(v);
    count_callback(start);
    return AGES_OK;
}

int32_t ages_ag_shim_render_voice(int32_t voice, float* data, int32_t frames, int32_t channels)
{
    return render_one(voice, data, frames, channels, OUT_MULTIPLY);
}

int32_t ages_ag_shim_render_voice_into(int32_t voice, float* data, int32_t frames, int32_t channels)
{
    return render_one(voice, data, frames, channels, OUT_WRITE);
}

static void flush_batch(voice** batch, uint32_t count, float* data, uint32_t frames, uint32_t channels)
{
    if (!count) return;
    const ages_ag_api* api = atomic_load_explicit(&g.api, memory_order_acquire);
    ages_plugin_ctx* ctx = atomic_load_explicit(&g.ctx, memory_order_acquire);
    if (api) {
        ages_ag_render_item items[BATCH_ITEMS];
        ages_ag_event events[BATCH_ITEMS * BATCH_EVENTS];
        memset(items, 0, sizeof items[0] * count);
        for (uint32_t i = 0; i < count; ++i) {
            items[i].instance = batch[i]->instance;
            items[i].out = data;
            items[i].out_channels = channels;
            items[i].flags = batch[i]->render_flags | AGES_AG_RENDER_MIX;
        }
        ages_ag_render_packet packet;
        memset(&packet, 0, sizeof packet);
        packet.size = (uint32_t)sizeof packet;
        packet.version = AGES_AG_RENDER_PACKET_VERSION;
        packet.items = items;
        packet.events = events;
        packet.item_count = count;
        packet.frames = frames;
        packet.events_per_item = BATCH_EVENTS;
        api->render_range(ctx, &packet, 0, count); /* per-item status says what failed */
        for (uint32_t i = 0; i < count; ++i) {
            voice* v = batch[i];
            take_item(v, &items[i], events + (size_t)i * BATCH_EVENTS, BATCH_EVENTS, v->rendered, 0);
            v->rendered += frames;
            voice_served(v, frames);
        }
    }
    for (uint32_t i = 0; i < count; ++i) voice_release(batch[i]);
}

int32_t ages_ag_shim_render_bus(int32_t bus, float* data, int32_t frames, int32_t channels)
{
    if (!data || frames <= 0 || bus < 0 || bus >= AGES_AG_SHIM_MAX_BUSES || channels <= 0 ||
        channels > (int32_t)AGES_AG_MAX_CHANNELS)
        return AGES_ERR_INVALID_ARG;
    const uint64_t start = now_ns();
    const int state = audio_enter();
    voice* batch[BATCH_ITEMS];
    uint32_t count = 0;
    const uint32_t high = atomic_load(&g.voice_high);
    for (uint32_t slot = 0; slot < high; ++slot) {
        voice* v = &g.voices[slot];
        if (atomic_load(&v->state) != VOICE_ACTIVE || atomic_load(&v->bus) != bus) continue;
        v = voice_acquire(voice_id(v));
        if (!v) continue;
        /* Straight into the bus buffer when nothing sits between library and output. */
        if (state == AGES_AG_SHIM_RUNNING && !v->count && !v->faded && v->channels == (uint32_t)channels &&
            v->gain_now == 1.0f && voice_gain(v) == 1.0f) {
            batch[count++] = v;
            if (count == BATCH_ITEMS) {
                flush_batch(batch, count, data, (uint32_t)frames, (uint32_t)channels);
                count = 0;
            }
        } else {
            voice_emit(v, data, (uint32_t)frames, (uint32_t)channels, state, OUT_ADD);
            voice_release(v);
        }
    }
    flush_batch(batch, count, data, (uint32_t)frames, (uint32_t)channels);
    audio_leave(state);
    count_callback(start);
    return AGES_OK;
}

/* ---- control ---------------------------------------------------------------- */

int32_t ages_ag_shim_version(void) { return AGES_AG_SHIM_VERSION; }

static int wait_no_audio(uint64_t timeout_ns)
{
    const uint64_t end = now_ns() + timeout_ns;
    while (atomic_load(&g.in_flight)) {
        if (now_ns() > end) return 0;
        pause_control();
    }
    return 1;
}

void ages_ag_shim_bind(const ages_ag_api* api, ages_plugin_ctx* ctx)
{
    const int state = atomic_load(&g.fence);
    if (state != AGES_AG_SHIM_FENCED) {
        atomic_store(&g.fence, AGES_AG_SHIM_FENCED);
        while (!wait_no_audio(1000000000u)) {
        }
    }
    atomic_store_explicit(&g.ctx, ctx, memory_order_release);
    atomic_store_explicit(&g.api, api, memory_order_release);
    if (state != AGES_AG_SHIM_FENCED) atomic_store(&g.fence, state);
}

static voice* control_voice(int32_t id)
{
    const uint32_t slot = ((uint32_t)id & 0xFFFFu) - 1u;
    if (id <= 0 || slot >= AGES_AG_SHIM_MAX_VOICES) return NULL;
    voice* v = &g.voices[slot];
    return atomic_load(&v->state) == VOICE_ACTIVE && atomic_load(&v->gen) == (uint32_t)id >> 16 ? v : NULL;
}

int32_t ages_ag_shim_voice_add(const ages_ag_shim_voice_desc* d)
{
    if (!d || d->size < sizeof *d || !d->instance.id || !d->channels || d->channels > AGES_AG_MAX_CHANNELS ||
        !d->sample_rate || !d->max_frames || d->max_frames > 1u << 16 || d->reserve_frames > 1u << 20 ||
        d->bus < -1 || d->bus >= AGES_AG_SHIM_MAX_BUSES)
        return AGES_ERR_INVALID_ARG;
    uint32_t slot = 0;
    while (slot < AGES_AG_SHIM_MAX_VOICES && atomic_load(&g.voices[slot].state) != VOICE_FREE) ++slot;
    if (slot == AGES_AG_SHIM_MAX_VOICES) return AGES_ERR_STATE;
    voice* v = &g.voices[slot];
    const uint32_t cap = d->reserve_frames + 2u * d->max_frames;
    float* ring = calloc((size_t)cap * d->channels, sizeof *ring);
    float* scratch = calloc((size_t)d->max_frames * d->channels, sizeof *scratch);
    if (!ring || !scratch) {
        free(ring);
        free(scratch);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    atomic_store(&v->gen, (atomic_load(&v->gen) + 1u) & 0x7FFFu);
    v->instance = d->instance;
    v->rate = d->sample_rate;
    v->channels = d->channels;
    v->max_frames = d->max_frames;
    v->cap = cap;
    v->render_flags = d->render_flags & (AGES_AG_RENDER_METER | AGES_AG_RENDER_VALUES);
    v->ring = ring;
    v->scratch = scratch;
    v->head = v->count = 0;
    v->rendered = 0;
    v->gain_now = 1.0f;
    v->faded = v->finished = v->finish_pending = 0;
    v->gap_epoch = v->gap_frames = 0;
    const float one = 1.0f;
    unsigned int bits;
    memcpy(&bits, &one, sizeof bits);
    atomic_store(&v->gain_bits, bits);
    atomic_store(&v->bus, d->bus);
    atomic_store(&v->status, AGES_AG_STATUS_PLAYING);
    atomic_store(&v->frames_out, 0);
    atomic_store(&v->prerolled, 0);
    atomic_store(&v->state, VOICE_ACTIVE);
    if (slot + 1u > atomic_load(&g.voice_high)) atomic_store(&g.voice_high, slot + 1u);
    return voice_id(v);
}

static void retire(voice* v)
{
    atomic_store(&v->state, VOICE_REMOVING);
    while (atomic_load(&v->users)) pause_control();
    free(v->ring);
    free(v->scratch);
    v->ring = v->scratch = NULL;
    atomic_store(&v->state, VOICE_FREE);
}

int32_t ages_ag_shim_voice_remove(int32_t id)
{
    voice* v = control_voice(id);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    retire(v);
    return AGES_OK;
}

int32_t ages_ag_shim_bus_assign(int32_t id, int32_t bus)
{
    voice* v = control_voice(id);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (bus < -1 || bus >= AGES_AG_SHIM_MAX_BUSES) return AGES_ERR_INVALID_ARG;
    atomic_store(&v->bus, bus);
    return AGES_OK;
}

int32_t ages_ag_shim_voice_gain(int32_t id, float gain)
{
    voice* v = control_voice(id);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (!(gain >= 0.0f && gain <= 16.0f)) return AGES_ERR_INVALID_ARG;
    unsigned int bits;
    memcpy(&bits, &gain, sizeof bits);
    atomic_store(&v->gain_bits, bits);
    return AGES_OK;
}

int32_t ages_ag_shim_voice_status(int32_t id, int32_t* out_status, uint64_t* out_frames)
{
    voice* v = control_voice(id);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    if (out_status) *out_status = atomic_load(&v->status);
    if (out_frames) *out_frames = atomic_load(&v->frames_out);
    return AGES_OK;
}

void ages_ag_shim_stats_reset(void)
{
    atomic_store(&g.events_dropped, 0);
    atomic_store(&g.render_errors, 0);
    atomic_store(&g.callbacks, 0);
    atomic_store(&g.frames, 0);
    atomic_store(&g.ns_last, 0);
    atomic_store(&g.ns_max, 0);
    atomic_store(&g.ns_total, 0);
    atomic_store(&g.underruns, 0);
    atomic_store(&g.underrun_frames, 0);
}

int32_t ages_ag_shim_stats_get(ages_ag_shim_stats* out)
{
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    uint32_t voices = 0;
    for (uint32_t i = 0; i < AGES_AG_SHIM_MAX_VOICES; ++i)
        voices += atomic_load(&g.voices[i].state) == VOICE_ACTIVE;
    out->voices = voices;
    out->events_dropped = atomic_load(&g.events_dropped);
    out->callbacks = atomic_load(&g.callbacks);
    out->frames = atomic_load(&g.frames);
    out->render_ns_last = atomic_load(&g.ns_last);
    out->render_ns_max = atomic_load(&g.ns_max);
    out->render_ns_total = atomic_load(&g.ns_total);
    out->underruns = atomic_load(&g.underruns);
    out->underrun_frames = atomic_load(&g.underrun_frames);
    out->render_errors = atomic_load(&g.render_errors);
    out->fence_state = (uint32_t)atomic_load(&g.fence);
    return AGES_OK;
}

void ages_ag_shim_reset(void)
{
    atomic_store(&g.fence, AGES_AG_SHIM_FENCED);
    while (!wait_no_audio(1000000000u)) {
    }
    for (uint32_t i = 0; i < AGES_AG_SHIM_MAX_VOICES; ++i)
        if (atomic_load(&g.voices[i].state) == VOICE_ACTIVE) retire(&g.voices[i]);
    atomic_store(&g.voice_high, 0);
    atomic_store(&g.ctx, NULL);
    atomic_store(&g.api, NULL);
    ages_ag_shim_event e;
    while (ages_ag_shim_drain_events(&e, 1)) {
    }
    ages_ag_shim_stats_reset();
    atomic_store(&g.fence, AGES_AG_SHIM_RUNNING);
}

/* ---- the fence -------------------------------------------------------------- */

int32_t ages_ag_shim_fence_state(void) { return atomic_load(&g.fence); }

int32_t ages_ag_shim_fence_preroll(uint32_t reserve_frames)
{
    if (atomic_load(&g.fence) != AGES_AG_SHIM_RUNNING) return AGES_ERR_STATE;
    atomic_store(&g.reserve_request, reserve_frames);
    atomic_store(&g.gap_max, 0);
    atomic_fetch_add(&g.epoch, 1);
    atomic_store(&g.fence, AGES_AG_SHIM_PREROLL);
    return AGES_OK;
}

static int all_prerolled(void)
{
    const uint32_t epoch = atomic_load(&g.epoch), high = atomic_load(&g.voice_high);
    for (uint32_t i = 0; i < high; ++i)
        if (atomic_load(&g.voices[i].state) == VOICE_ACTIVE && atomic_load(&g.voices[i].prerolled) != epoch) return 0;
    return 1;
}

int32_t ages_ag_shim_fence_close(uint32_t timeout_ms)
{
    if (atomic_load(&g.fence) != AGES_AG_SHIM_PREROLL) return AGES_ERR_STATE;
    /* A voice that is not being rendered (paused source) never pre-rolls: it has
     * nothing to lose, so running into the timeout is not an error. */
    const uint64_t end = now_ns() + (uint64_t)timeout_ms * 1000000u;
    while (!all_prerolled() && now_ns() < end) pause_control();
    atomic_store(&g.fence, AGES_AG_SHIM_FENCED);
    if (wait_no_audio(1000000000u)) return AGES_OK;
    atomic_store(&g.fence, AGES_AG_SHIM_RUNNING);
    return AGES_ERR_STATE;
}

int32_t ages_ag_shim_fence_open(uint32_t* out_underrun_frames)
{
    if (atomic_load(&g.fence) == AGES_AG_SHIM_RUNNING) return AGES_ERR_STATE;
    if (out_underrun_frames) *out_underrun_frames = atomic_load(&g.gap_max);
    atomic_store(&g.fence, AGES_AG_SHIM_RUNNING);
    return AGES_OK;
}
