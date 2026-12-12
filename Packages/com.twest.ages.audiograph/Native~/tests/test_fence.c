/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * The shim's fence against a fake library (docs/systems/audiograph/DESIGN.md
 * 8.1): a stateful oscillator whose output is only right if its state moves
 * across a swap exactly once. Prints "AGES-PASS ag shim fence" or AGES-FAIL.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ages_ag_shim.h"

#define VOICES   8   /* 0..3 on their own source, 4..7 on bus 0 */
#define CH       2
#define FRAMES   1024u
#define RESERVE  4096u
#define SLOTS    1024
#define FINISHER 2   /* this voice finishes */
#define FINISH_AT 50000u
#define TRIGGER_EVERY 5000u

static int failures;
#define CHECK(c, ...)                                      \
    do {                                                   \
        if (!(c)) {                                        \
            ++failures;                                    \
            printf("  failed line %d: ", __LINE__);        \
            printf(__VA_ARGS__);                           \
            printf("\n");                                  \
        }                                                  \
    } while (0)

/* ---- the fake library ------------------------------------------------------- */

typedef struct fake_voice {
    float s, c;     /* a rotating phasor: any lost or repeated frame shows */
    uint64_t t;
    uint32_t alive;
} fake_voice;

struct ages_plugin_ctx {
    fake_voice v[SLOTS];
    atomic_int poisoned;
};

static atomic_uint bad_renders; /* dead instance or retired context */

static ages_result AGES_CALL fake_render(ages_plugin_ctx* ctx, const ages_ag_render_packet* p, uint32_t begin,
                                         uint32_t end)
{
    for (uint32_t i = begin; i < end; ++i) {
        ages_ag_render_item* it = &p->items[i];
        const uint32_t slot = (uint32_t)it->instance.id - 1u;
        fake_voice* v = &ctx->v[slot % SLOTS];
        if (atomic_load(&ctx->poisoned) || !v->alive) {
            atomic_fetch_add(&bad_renders, 1);
            it->status = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        ages_ag_event* ev = p->events ? p->events + (size_t)i * p->events_per_item : NULL;
        uint32_t events = 0, written = 0;
        const float k = 0.01f + 0.003f * (float)(slot % 8u);
        const float cs = cosf(k), sn = sinf(k);
        for (uint32_t f = 0; f < p->frames; ++f) {
            float x = 0.0f;
            const int finished = slot == FINISHER && v->t >= FINISH_AT;
            if (!finished) {
                const float s = v->s * cs + v->c * sn, c = v->c * cs - v->s * sn;
                v->s = s;
                v->c = c;
                x = 0.5f * s;
                written = f + 1;
                if (v->t % TRIGGER_EVERY == 0 && ev && events < p->events_per_item) {
                    ages_ag_event e = { AGES_AG_EVENT_TRIGGER, 0, f, AGES_AG_TYPE_NONE, v->t };
                    ev[events++] = e;
                }
            }
            if (slot == FINISHER && v->t == FINISH_AT && ev && events < p->events_per_item) {
                ages_ag_event e = { AGES_AG_EVENT_FINISHED, 0, f, AGES_AG_TYPE_NONE, 0 };
                ev[events++] = e;
            }
            for (uint32_t c = 0; c < it->out_channels; ++c) {
                const float y = c ? -x : x;
                if (it->flags & AGES_AG_RENDER_MIX) it->out[f * it->out_channels + c] += y;
                else it->out[f * it->out_channels + c] = y;
            }
            ++v->t;
        }
        it->status = slot == FINISHER && v->t > FINISH_AT ? AGES_AG_STATUS_FINISHED : AGES_AG_STATUS_PLAYING;
        it->frames_written = written;
        it->event_count = events;
    }
    return AGES_OK;
}

static ages_ag_api api;
static ages_plugin_ctx contexts[2];
static int live; /* index of the bound context */

static void fake_reset(void)
{
    memset(contexts, 0, sizeof contexts);
    for (int i = 0; i < VOICES; ++i) {
        contexts[0].v[i].c = 1.0f;
        contexts[0].v[i].alive = 1;
    }
    live = 0;
    memset(&api, 0, sizeof api);
    api.size = sizeof api;
    api.render_range = fake_render;
}

/* The swap itself: state_save of the old context, state_load into the new one,
 * the old one destroyed. Only legal while fenced. */
static void fake_commit(void)
{
    const int next = !live;
    memcpy(contexts[next].v, contexts[live].v, sizeof contexts[live].v);
    atomic_store(&contexts[next].poisoned, 0);
    atomic_store(&contexts[live].poisoned, 1);
    memset(contexts[live].v, 0x5A, sizeof contexts[live].v);
    live = next;
}

/* ---- streams ---------------------------------------------------------------- */

typedef struct streams {
    uint64_t hash[5];       /* voices 0..3, bus 0 */
    uint64_t event_sum[VOICES];
    uint64_t finish_frame;
    int finish_events;
} streams;

static void hash_floats(uint64_t* h, const float* p, size_t n)
{
    const unsigned char* b = (const unsigned char*)p;
    for (size_t i = 0; i < n * sizeof *p; ++i) *h = (*h ^ b[i]) * 1099511628211u;
}

static int32_t ids[VOICES];

static void add_voices(void)
{
    ages_ag_shim_reset();
    fake_reset();
    ages_ag_shim_bind(&api, &contexts[0]);
    for (int i = 0; i < VOICES; ++i) {
        ages_ag_shim_voice_desc d = { sizeof d, 1, { (uint64_t)i + 1 }, 48000, CH, FRAMES, RESERVE,
                                      i < 4 ? -1 : 0, 0 };
        ids[i] = ages_ag_shim_voice_add(&d);
        CHECK(ids[i] > 0, "voice_add %d", ids[i]);
    }
}

static void drain(streams* out)
{
    ages_ag_shim_event e[256];
    uint32_t n;
    while ((n = ages_ag_shim_drain_events(e, 256))) {
        for (uint32_t i = 0; i < n; ++i) {
            for (int v = 0; v < VOICES; ++v) {
                if (e[i].voice != ids[v]) continue;
                out->event_sum[v] += (e[i].frame * 31u + 7u) * (uint64_t)e[i].kind + e[i].bits;
                if (e[i].kind == AGES_AG_EVENT_FINISHED) {
                    out->finish_frame = e[i].frame;
                    ++out->finish_events;
                }
            }
        }
    }
}

/* One audio callback of `frames`: the four sources, then the bus. */
static void callback(float (*buf)[1024 * CH], uint32_t frames)
{
    for (int i = 0; i < 4; ++i) ages_ag_shim_render_voice_into(ids[i], buf[i], (int32_t)frames, CH);
    memset(buf[4], 0, sizeof(float) * frames * CH);
    ages_ag_shim_render_bus(0, buf[4], (int32_t)frames, CH);
}

static void run_plain(streams* out, uint32_t callbacks)
{
    static float buf[5][1024 * CH];
    memset(out, 0, sizeof *out);
    add_voices();
    for (uint32_t k = 0; k < callbacks; ++k) {
        callback(buf, FRAMES);
        for (int i = 0; i < 5; ++i) hash_floats(&out->hash[i], buf[i], FRAMES * CH);
        drain(out);
    }
}

static int same(const streams* a, const streams* b)
{
    return !memcmp(a->hash, b->hash, sizeof a->hash) && !memcmp(a->event_sum, b->event_sum, sizeof a->event_sum) &&
           a->finish_frame == b->finish_frame && a->finish_events == b->finish_events;
}

static void nap(long ns)
{
    struct timespec ts = { 0, ns };
    nanosleep(&ts, NULL);
}

/* ---- 1: 1000 swaps against a running audio thread --------------------------- */

typedef struct audio_thread {
    atomic_int stop;
    atomic_uint callbacks;
    streams out;
} audio_thread;

static void* audio_main(void* arg)
{
    static float buf[5][1024 * CH];
    audio_thread* a = arg;
    int fenced = 0;
    while (!atomic_load(&a->stop)) {
        /* A real device gives the control thread tens of milliseconds of fence;
         * here the clock is the callback count: at most 3 callbacks per fence. */
        while (ages_ag_shim_fence_state() == AGES_AG_SHIM_FENCED && fenced >= 2) sched_yield();
        fenced = ages_ag_shim_fence_state() == AGES_AG_SHIM_FENCED ? fenced + 1 : 0;
        callback(buf, FRAMES);
        for (int i = 0; i < 5; ++i) hash_floats(&a->out.hash[i], buf[i], FRAMES * CH);
        atomic_fetch_add(&a->callbacks, 1);
    }
    return NULL;
}

static void test_swaps(void)
{
    static audio_thread a;
    static streams reference;
    memset(&a, 0, sizeof a);
    add_voices();
    pthread_t thread;
    pthread_create(&thread, NULL, audio_main, &a);
    unsigned seed = 12345, worst = 0;
    int swaps = 0;
    for (; swaps < 1000; ++swaps) {
        seed = seed * 1103515245u + 12345u;
        const unsigned target = atomic_load(&a.callbacks) + (seed >> 16) % 5u;
        while (atomic_load(&a.callbacks) < target) sched_yield();
        CHECK(ages_ag_shim_fence_preroll(RESERVE) == AGES_OK, "preroll");
        CHECK(ages_ag_shim_fence_close(5000) == AGES_OK, "close");
        fake_commit();
        ages_ag_shim_bind(&api, &contexts[live]);
        uint32_t gap = 0;
        CHECK(ages_ag_shim_fence_open(&gap) == AGES_OK, "open");
        if (gap > worst) worst = gap;
        drain(&a.out);
        if (failures) break;
    }
    /* Past the finish, and past the last reserve: its triggers were reported when
     * it was rendered, so it must be served before the streams are compared. */
    unsigned last = atomic_load(&a.callbacks) + RESERVE / FRAMES + 4;
    if (last < FINISH_AT / FRAMES + 20) last = FINISH_AT / FRAMES + 20;
    while (atomic_load(&a.callbacks) < last) sched_yield();
    atomic_store(&a.stop, 1);
    pthread_join(thread, NULL);
    drain(&a.out);

    int32_t status = 0;
    uint64_t served = 0;
    CHECK(ages_ag_shim_voice_status(ids[FINISHER], &status, &served) == AGES_OK && status == AGES_AG_STATUS_FINISHED,
          "finisher status %d", status);
    ages_ag_shim_stats stats = { .size = sizeof stats, .version = 1 };
    ages_ag_shim_stats_get(&stats);
    const unsigned callbacks = atomic_load(&a.callbacks);
    run_plain(&reference, callbacks);
    CHECK(same(&a.out, &reference), "output or events differ from the unswapped run (finish %llu/%llu, %d/%d)",
          (unsigned long long)a.out.finish_frame, (unsigned long long)reference.finish_frame, a.out.finish_events,
          reference.finish_events);
    CHECK(reference.finish_events == 1 && reference.finish_frame == FINISH_AT, "reference finish");
    CHECK(!stats.underruns && !worst, "underruns %llu, gap %u", (unsigned long long)stats.underruns, worst);
    CHECK(!stats.events_dropped && !stats.render_errors, "dropped %u, errors %u", stats.events_dropped,
          stats.render_errors);
    CHECK(!atomic_load(&bad_renders), "%u renders of a retired context", atomic_load(&bad_renders));
    printf("  swaps %d over %u callbacks: bit-exact, %llu underruns\n", swaps, callbacks,
           (unsigned long long)stats.underruns);
}

/* ---- 2: forced slow commit; 3: aborted swap; 4: mixed callback sizes -------- */

#define N 20
static float ref_buf[N][5][1024 * CH];
static float got_buf[N][5][1024 * CH];

static void record_reference(void)
{
    add_voices();
    for (int k = 0; k < N; ++k) callback(ref_buf[k], FRAMES);
}

static int block_is(int k, int ref_k, int fade_out, int fade_in)
{
    for (int s = 0; s < 5; ++s) {
        for (uint32_t f = 0; f < FRAMES; ++f) {
            float gain = 1.0f;
            if (fade_out && f >= FRAMES - 64u) gain = (float)(FRAMES - 1u - f) / 64.0f;
            if (fade_in && f < 64u) gain = (float)f / 64.0f;
            for (int c = 0; c < CH; ++c) {
                const float want = ref_k < 0 ? 0.0f : ref_buf[ref_k][s][f * CH + c] * gain;
                if (fabsf(got_buf[k][s][f * CH + c] - want) > (gain == 1.0f ? 0.0f : 1e-6f)) return 0;
            }
        }
    }
    return 1;
}

static void test_slow_commit(void)
{
    record_reference();
    add_voices();
    int k = 0;
    for (; k < 4; ++k) callback(got_buf[k], FRAMES);
    CHECK(ages_ag_shim_fence_preroll(RESERVE) == AGES_OK, "preroll");
    callback(got_buf[k], FRAMES), ++k;        /* 4: pre-rolls 4 callbacks ahead */
    CHECK(ages_ag_shim_fence_close(0) == AGES_OK, "close");
    for (; k < 13; ++k) callback(got_buf[k], FRAMES); /* 5..12 while "committing" */
    fake_commit();
    ages_ag_shim_bind(&api, &contexts[live]);
    uint32_t gap = 0;
    CHECK(ages_ag_shim_fence_open(&gap) == AGES_OK, "open");
    for (; k < N; ++k) callback(got_buf[k], FRAMES);

    for (int i = 0; i < 8; ++i) CHECK(block_is(i, i, 0, 0), "before the end of the reserve, block %d", i);
    CHECK(block_is(8, 8, 1, 0), "last reserve block fades out");
    for (int i = 9; i < 13; ++i) CHECK(block_is(i, -1, 0, 0), "underrun is silent, block %d", i);
    CHECK(block_is(13, 9, 0, 1), "resume fades in where it stopped");
    for (int i = 14; i < N; ++i) CHECK(block_is(i, i - 4, 0, 0), "after resume, block %d", i);
    ages_ag_shim_stats stats = { .size = sizeof stats, .version = 1 };
    ages_ag_shim_stats_get(&stats);
    CHECK(gap == 4 * FRAMES, "reported gap %u", gap);
    CHECK(stats.underrun_frames == 4ull * FRAMES * VOICES, "underrun frames %llu",
          (unsigned long long)stats.underrun_frames);
    printf("  slow commit: faded out, %u frames reported (%.1f ms), faded in\n", gap, gap / 48.0);
}

static void test_abort(void)
{
    record_reference();
    add_voices();
    int k = 0;
    for (; k < 3; ++k) callback(got_buf[k], FRAMES);
    ages_ag_shim_fence_preroll(RESERVE);
    callback(got_buf[k], FRAMES), ++k;
    ages_ag_shim_fence_close(0);
    callback(got_buf[k], FRAMES), ++k;
    uint32_t gap = 0;
    ages_ag_shim_fence_open(&gap); /* aborted: same table, same context */
    for (; k < N; ++k) callback(got_buf[k], FRAMES);
    for (int i = 0; i < N; ++i) CHECK(block_is(i, i, 0, 0), "abort changed block %d", i);
    CHECK(!gap, "gap %u", gap);
    printf("  aborted swap: bit-exact\n");
}

static void test_sizes(void)
{
    static const uint32_t sizes[] = { 256, 480, 1024, 64, 735, 512, 1024, 32 };
    static float buf[5][1024 * CH];
    streams a, b;
    uint32_t total = 0;
    /* Reference in 1024s, swapped run in odd sizes: hash the sample streams. */
    run_plain(&a, 64);
    add_voices();
    memset(&b, 0, sizeof b);
    for (int k = 0; total < 64 * FRAMES; ++k) {
        uint32_t frames = sizes[k % 8];
        if (frames > 64 * FRAMES - total) frames = 64 * FRAMES - total;
        if (k % 7 == 3) {
            ages_ag_shim_fence_preroll(RESERVE);
            callback(buf, frames);
            for (int i = 0; i < 5; ++i) hash_floats(&b.hash[i], buf[i], frames * CH);
            total += frames;
            ages_ag_shim_fence_close(0);
            if (total < 64 * FRAMES) {
                frames = 64 * FRAMES - total < 512 ? 64 * FRAMES - total : 512;
                callback(buf, frames);
                for (int i = 0; i < 5; ++i) hash_floats(&b.hash[i], buf[i], frames * CH);
                total += frames;
            }
            fake_commit();
            ages_ag_shim_bind(&api, &contexts[live]);
            ages_ag_shim_fence_open(NULL);
        } else {
            callback(buf, frames);
            for (int i = 0; i < 5; ++i) hash_floats(&b.hash[i], buf[i], frames * CH);
            total += frames;
        }
        drain(&b);
    }
    CHECK(!memcmp(a.hash, b.hash, sizeof a.hash), "odd callback sizes change the stream");
    printf("  mixed callback sizes with swaps: bit-exact\n");
}

/* The DC-clip path multiplies the graph into the engine's spatial gains. */
static void test_multiply(void)
{
    static float a[FRAMES * CH], b[FRAMES * CH];
    add_voices();
    ages_ag_shim_render_voice_into(ids[0], a, FRAMES, CH);
    add_voices();
    for (uint32_t i = 0; i < FRAMES * CH; ++i) b[i] = i % 2 ? 0.25f : 0.75f;
    ages_ag_shim_render_voice(ids[0], b, FRAMES, CH);
    for (uint32_t i = 0; i < FRAMES * CH; ++i) CHECK(b[i] == a[i] * (i % 2 ? 0.25f : 0.75f), "sample %u", i);
    ages_ag_shim_voice_remove(ids[0]);
    for (uint32_t i = 0; i < FRAMES * CH; ++i) b[i] = 1.0f;
    CHECK(ages_ag_shim_render_voice(ids[0], b, FRAMES, CH) == AGES_ERR_INVALID_HANDLE, "removed voice");
    CHECK(b[0] == 0.0f && b[FRAMES * CH - 1] == 0.0f, "the DC input must not leak");
}

/* ---- 5: add and remove voices under a running audio thread ------------------ */

static atomic_int churn_stop;
static atomic_int churn_id;

static void* churn_audio(void* arg)
{
    static float bus[256 * CH], own[256 * CH];
    (void)arg;
    while (!atomic_load(&churn_stop)) {
        memset(bus, 0, sizeof bus);
        ages_ag_shim_render_bus(1, bus, 256, CH);
        const int id = atomic_load(&churn_id);
        if (id) ages_ag_shim_render_voice_into(id, own, 256, CH);
    }
    return NULL;
}

static void test_churn(void)
{
    add_voices();
    atomic_store(&bad_renders, 0);
    atomic_store(&churn_stop, 0);
    pthread_t thread;
    pthread_create(&thread, NULL, churn_audio, NULL);
    int32_t held[16] = { 0 };
    uint32_t inst[16] = { 0 };
    for (int k = 0; k < 4000; ++k) {
        const int h = (k * 7) % 16;
        if (held[h]) {
            atomic_store(&churn_id, 0);
            CHECK(ages_ag_shim_voice_remove(held[h]) == AGES_OK, "remove");
            contexts[0].v[inst[h]].alive = 0; /* instance_destroy: must be safe now */
        }
        inst[h] = 16u + (uint32_t)h;
        contexts[0].v[inst[h]] = (fake_voice){ 0.0f, 1.0f, 0, 1 };
        ages_ag_shim_voice_desc d = { sizeof d, 1, { inst[h] + 1u }, 48000, CH, 256, 1024, h % 3 ? 1 : -1, 0 };
        held[h] = ages_ag_shim_voice_add(&d);
        CHECK(held[h] > 0, "add %d", held[h]);
        if (!(h % 3)) atomic_store(&churn_id, held[h]);
        if (k % 64 == 0) nap(100000);
        if (failures) break;
    }
    atomic_store(&churn_stop, 1);
    pthread_join(thread, NULL);
    CHECK(!atomic_load(&bad_renders), "%u renders after remove returned", atomic_load(&bad_renders));
    printf("  4000 voice add/remove under rendering: no render after remove\n");
}

int main(void)
{
    test_swaps();
    test_slow_commit();
    test_abort();
    test_sizes();
    test_multiply();
    test_churn();
    ages_ag_shim_reset();
    printf(failures ? "AGES-FAIL ag shim fence (%d)\n" : "AGES-PASS ag shim fence\n", failures);
    return failures ? 1 : 0;
}
