// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Analyzer objects: input history, results behind a sequence lock, offline
// runs and the AMAN chunk. The kernels are in epic/analysis/.
#include <math.h>
#include <string.h>

#include "ages/core/handle_pool.hpp"
#include "epic/analysis/analysis.hpp"
#include "src/am_internal.hpp"
#include "src/fft.hpp"

namespace ages {
namespace am {

struct Analyzer {
    uint64_t id;
    ages_am_analyzer_desc desc; /* with the defaults filled in */
    uint32_t hop, window, fft, stride, rows, values;
    uint32_t after, every; /* windows before the first result and between results */
    MeterConfig meter;
    LoudnessConfig loudness;
    PitchConfig pitch;
    SpectrumConfig spectrum;
    OnsetConfig onset;
    OnsetState onset_state;
    LkfsConfig lkfs;
    LkfsState lkfs_state;
    float* onset_mel;
    float* onset_previous;
    float* onset_history;
    float* kind_memory; /* LKFS histories or the spectrum kernel */
    MeterChannel channels[AGES_AM_MAX_CHANNELS];
    /* One allocation, cut into these. */
    float* memory;
    float* history; /* window frames, interleaved, oldest first */
    float* pending; /* hop frames */
    float* cosines;
    float* sines;
    float* table_a; /* loudness: window; */
    float* table_b; /* loudness: curve weights */
    float* scratch;
    float* current;
    float* published;
    uint32_t fill;
    uint64_t frames;
    /* Guarded by `lock`: odd while the audio thread writes. */
    uint32_t lock;
    uint32_t sequence;
    uint64_t result_frames;
};

struct Analysis {
    HandlePool pool;
    Analyzer* items[AGES_AM_MAX_ANALYZERS]; /* read by the audio thread */
};

namespace {

constexpr uint32_t kAnalysisChunkVersion = 1;

/* Validates and fills in the defaults. */
ages_result resolve(const ages_am_analyzer_desc* in, ages_am_analyzer_desc* out)
{
    if (!in || in->size < sizeof *in || in->version != 1) return AGES_ERR_INVALID_ARG;
    ages_am_analyzer_desc d = *in;
    d.size = sizeof d;
    if (d.kind < AGES_AM_ANALYZER_METER || d.kind > AGES_AM_ANALYZER_ONSET) return AGES_ERR_INVALID_ARG;
    if (!d.channels || d.channels > AGES_AM_MAX_CHANNELS || d.sample_rate < 8000u || d.sample_rate > 384000u)
        return AGES_ERR_INVALID_ARG;
    const float floats[] = {d.attack_ms, d.release_ms, d.peak_hold_ms, d.clip_threshold,
                            d.min_hz,    d.max_hz,     d.threshold,    d.noise_floor_db};
    for (float v : floats)
        if (!__builtin_isfinite(v)) return AGES_ERR_INVALID_ARG;
    if (d.kind == AGES_AM_ANALYZER_METER && (d.mode < AGES_AM_METER_MEAN_SQUARED || d.mode > AGES_AM_METER_PEAK))
        return AGES_ERR_INVALID_ARG;
    if (!(d.clip_threshold > 0.0f)) d.clip_threshold = 1.0f;
    if (!(d.peak_hold_ms > 0.0f)) d.peak_hold_ms = 100.0f;
    if (!d.hop_frames) d.hop_frames = (d.sample_rate + 50u) / 100u;
    if (d.hop_frames > AGES_AM_MAX_FFT) return AGES_ERR_INVALID_ARG;
    if (d.kind == AGES_AM_ANALYZER_LOUDNESS) {
        if (!d.fft_size) d.fft_size = 8192u;
        if (d.fft_size < 64u || d.fft_size > AGES_AM_MAX_FFT || (d.fft_size & (d.fft_size - 1u)))
            return AGES_ERR_INVALID_ARG;
    }
    if (d.kind == AGES_AM_ANALYZER_SPECTRUM) {
        if (d.mode < AGES_AM_SCALE_LINEAR || d.mode > AGES_AM_SCALE_CONSTANT_Q || d.bands > AGES_AM_MAX_BANDS)
            return AGES_ERR_INVALID_ARG;
        if (!d.fft_size) d.fft_size = d.mode == AGES_AM_SCALE_LINEAR ? 512u : 1024u;
        if (d.fft_size < 64u || d.fft_size > AGES_AM_MAX_FFT || (d.fft_size & (d.fft_size - 1u)))
            return AGES_ERR_INVALID_ARG;
    }
    if (d.kind == AGES_AM_ANALYZER_ONSET && d.hop_frames > AGES_AM_MAX_FFT / 4u) return AGES_ERR_INVALID_ARG;
    *out = d;
    return AGES_OK;
}

void analyzer_free(const Host& host, Analyzer* a)
{
    if (!a) return;
    host.free(a->memory);
    host.destroy(a);
}

/* `desc` has been resolved. Null when out of memory. */
Analyzer* analyzer_new(const Host& host, const ages_am_analyzer_desc& desc)
{
    Analyzer* a = host.create<Analyzer>();
    if (!a) return nullptr;
    a->desc = desc;
    a->hop = desc.hop_frames;
    size_t tables = 0, scratch = 0, extra = 0;
    a->after = a->every = 1u;
    if (desc.kind == AGES_AM_ANALYZER_METER) {
        a->window = a->hop;
        a->stride = 4;
        a->rows = desc.channels + 1u;
    } else if (desc.kind == AGES_AM_ANALYZER_LOUDNESS) {
        a->window = a->fft = desc.fft_size;
        a->stride = 2;
        a->rows = desc.channels + 1u;
        tables = a->fft;
        scratch = size_t(2) * a->fft;
    } else if (desc.kind == AGES_AM_ANALYZER_LKFS) {
        a->window = a->fft = kLkfsFft;
        a->stride = 7;
        a->rows = 1u;
        tables = a->fft;
        scratch = size_t(2) * a->fft;
        /* The hop and counts depend only on the sample rate. */
        float* build = host.alloc<float>(size_t(2) * kLkfsFft);
        if (!build) {
            host.destroy(a);
            return nullptr;
        }
        a->lkfs = lkfs_config(desc, build, build + kLkfsFft);
        host.free(build);
        a->hop = a->lkfs.hop;
        a->after = a->lkfs.windows;
        a->every = a->lkfs.every;
        extra = lkfs_memory(a->lkfs);
    } else if (desc.kind == AGES_AM_ANALYZER_SPECTRUM) {
        a->spectrum = spectrum_config(desc);
        a->window = a->fft = a->spectrum.fft;
        a->stride = 1;
        a->rows = a->spectrum.bands;
        tables = a->fft; /* table_a: window */
        scratch = size_t(2) * a->fft;
        if (a->spectrum.scale != AGES_AM_SCALE_LINEAR) {
            /* Size the sparse kernel before the one allocation. */
            float* row = host.alloc<float>(a->fft / 2u + 1u);
            if (!row) {
                host.destroy(a);
                return nullptr;
            }
            extra = size_t(2) * a->rows;
            for (uint32_t band = 0; band < a->rows; ++band) {
                uint32_t start = 0;
                extra += spectrum_kernel(a->spectrum, desc, band, row, &start);
            }
            host.free(row);
        }
    } else if (desc.kind == AGES_AM_ANALYZER_ONSET) {
        a->onset = onset_config(desc);
        a->window = a->onset.mel.frames;
        a->fft = a->onset.mel.fft;
        a->stride = 2;
        a->rows = 1u;
        tables = a->fft;
        scratch = size_t(2) * a->fft;
        float* row = host.alloc<float>(a->fft / 2u + 1u);
        if (!row) {
            host.destroy(a);
            return nullptr;
        }
        /* Kernel bounds and weights, mel bands, lagged bands, strength ring. */
        extra = size_t(2) * kOnsetBands + size_t(kOnsetBands) * (kOnsetLag + 1u) + onset_ring(a->onset);
        const ages_am_analyzer_desc kernel = onset_kernel_desc(desc);
        for (uint32_t band = 0; band < kOnsetBands; ++band) {
            uint32_t start = 0;
            extra += spectrum_kernel(a->onset.mel, kernel, band, row, &start);
        }
        host.free(row);
    } else {
        a->pitch = pitch_config(desc);
        a->window = a->fft = a->pitch.window;
        a->stride = 2;
        a->rows = 1u;
        scratch = size_t(6) * a->window;
    }
    if (a->hop > a->window) a->hop = a->window;
    a->values = a->rows * a->stride;
    const size_t history = size_t(a->window) * desc.channels;
    const size_t pending = size_t(a->hop) * desc.channels;
    const size_t total = history + pending + a->fft + 2 * tables + scratch + 2 * size_t(a->values) + extra;
    a->memory = host.alloc<float>(total);
    if (!a->memory) {
        host.destroy(a);
        return nullptr;
    }
    memset(a->memory, 0, total * sizeof(float));
    float* p = a->memory;
    const auto take = [&p](size_t count) {
        float* at = p;
        p += count;
        return at;
    };
    a->history = take(history);
    a->pending = take(pending);
    a->cosines = take(a->fft / 2);
    a->sines = take(a->fft / 2);
    a->table_a = take(tables);
    a->table_b = take(tables);
    a->scratch = take(scratch);
    a->current = take(a->values);
    a->published = take(a->values);
    a->kind_memory = take(extra);
    if (a->fft) fft_twiddles(a->fft, a->cosines, a->sines);
    if (desc.kind == AGES_AM_ANALYZER_METER) a->meter = meter_config(desc);
    if (desc.kind == AGES_AM_ANALYZER_LOUDNESS) a->loudness = loudness_config(desc, a->fft, a->table_a, a->table_b);
    if (desc.kind == AGES_AM_ANALYZER_LKFS) a->lkfs = lkfs_config(desc, a->table_a, a->table_b);
    if (desc.kind == AGES_AM_ANALYZER_SPECTRUM) {
        for (uint32_t i = 0; i < a->fft; ++i) {
            const float phase = 6.2831853f * float(i) / float(a->fft - 1u);
            a->table_a[i] = a->spectrum.scale == AGES_AM_SCALE_LINEAR
                                ? 1.0f
                                : 0.42f - 0.5f * cosf(phase) + 0.08f * cosf(2.0f * phase);
        }
        if (a->spectrum.scale != AGES_AM_SCALE_LINEAR) {
            /* Bounds, then the rows; each row is built in the scratch space. */
            float* weights = a->kind_memory + size_t(2) * a->rows;
            for (uint32_t band = 0; band < a->rows; ++band) {
                uint32_t start = 0;
                const uint32_t count = spectrum_kernel(a->spectrum, desc, band, a->scratch, &start);
                memcpy(weights, a->scratch, size_t(count) * sizeof(float));
                weights += count;
                a->kind_memory[2u * band] = float(start);
                a->kind_memory[2u * band + 1u] = float(count);
            }
        }
    }
    if (desc.kind == AGES_AM_ANALYZER_ONSET) {
        for (uint32_t i = 0; i < a->window; ++i) {
            const float phase = 6.2831853f * float(i) / float(a->window - 1u);
            a->table_a[i] = 0.42f - 0.5f * cosf(phase) + 0.08f * cosf(2.0f * phase);
        }
        const ages_am_analyzer_desc kernel = onset_kernel_desc(desc);
        float* weights = a->kind_memory + size_t(2) * kOnsetBands;
        for (uint32_t band = 0; band < kOnsetBands; ++band) {
            uint32_t start = 0;
            const uint32_t count = spectrum_kernel(a->onset.mel, kernel, band, a->scratch, &start);
            memcpy(weights, a->scratch, size_t(count) * sizeof(float));
            weights += count;
            a->kind_memory[2u * band] = float(start);
            a->kind_memory[2u * band + 1u] = float(count);
        }
        /* The last values of the block: bands, lagged bands, ring. */
        a->onset_history = a->kind_memory + extra - onset_ring(a->onset);
        a->onset_previous = a->onset_history - size_t(kOnsetBands) * kOnsetLag;
        a->onset_mel = a->onset_previous - kOnsetBands;
    }
    return a;
}

/* A full hop is pending: slide the window, compute and publish. True when
 * there is a new result. */
bool analyzer_step(Analyzer& a)
{
    const size_t channels = a.desc.channels;
    memmove(a.history, a.history + a.hop * channels, (a.window - a.hop) * channels * sizeof(float));
    memcpy(a.history + (a.window - a.hop) * channels, a.pending, a.hop * channels * sizeof(float));
    a.frames += a.hop;
    if (a.frames < a.window) return false;
    if (a.desc.kind == AGES_AM_ANALYZER_METER)
        meter_run(a.meter, a.channels, a.history, a.window, a.current);
    else if (a.desc.kind == AGES_AM_ANALYZER_LOUDNESS)
        loudness_run(a.loudness, a.history, a.table_a, a.table_b, a.cosines, a.sines, a.scratch, a.scratch + a.fft,
                     a.current);
    else if (a.desc.kind == AGES_AM_ANALYZER_LKFS) {
        if (!lkfs_run(a.lkfs, a.lkfs_state, a.kind_memory, a.history, a.table_a, a.table_b, a.cosines, a.sines,
                      a.scratch, a.scratch + a.fft, a.current))
            return false;
    } else if (a.desc.kind == AGES_AM_ANALYZER_SPECTRUM)
        spectrum_run(a.spectrum, a.history, a.table_a, a.kind_memory, a.kind_memory + size_t(2) * a.rows, a.cosines,
                     a.sines, a.scratch, a.scratch + a.fft, a.current);
    else if (a.desc.kind == AGES_AM_ANALYZER_ONSET) {
        spectrum_run(a.onset.mel, a.history, a.table_a, a.kind_memory, a.kind_memory + size_t(2) * kOnsetBands,
                     a.cosines, a.sines, a.scratch, a.scratch + a.fft, a.onset_mel);
        const float strength = onset_strength(a.onset_state, a.onset_mel, a.onset_previous);
        a.current[0] = strength;
        a.current[1] = onset_push(a.onset, a.onset_state, a.onset_history, strength) ? 1.0f : 0.0f;
    } else
        pitch_run(a.pitch, a.history, a.cosines, a.sines, a.scratch, a.current);

    __atomic_store_n(&a.lock, a.lock + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(a.published, a.current, size_t(a.values) * sizeof(float));
    a.result_frames = a.frames;
    ++a.sequence;
    __atomic_store_n(&a.lock, a.lock + 1u, __ATOMIC_RELEASE);
    return true;
}

/* Copies up to `capacity` values and the matching counters. False if the
 * writer kept changing them. */
bool analyzer_snapshot(const Analyzer& a, float* values, uint32_t capacity, uint32_t* sequence, uint64_t* frames)
{
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const uint32_t before = __atomic_load_n(&a.lock, __ATOMIC_ACQUIRE);
        if (before & 1u) continue;
        const uint32_t count = capacity < a.values ? capacity : a.values;
        if (count) memcpy(values, a.published, size_t(count) * sizeof(float));
        *sequence = a.sequence;
        *frames = a.result_frames;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&a.lock, __ATOMIC_RELAXED) == before) return true;
    }
    return false;
}

/* Audio-safe: does not touch the pool, whose arrays can move. */
Analyzer* analyzer_find(const ages_plugin_ctx* ctx, ages_am_analyzer analyzer)
{
    const uint32_t index = HandlePool::index(analyzer.id);
    if (index >= AGES_AM_MAX_ANALYZERS) return nullptr;
    Analyzer* a = __atomic_load_n(&ctx->analysis->items[index], __ATOMIC_ACQUIRE);
    return a && a->id == analyzer.id ? a : nullptr;
}

}  // namespace

ages_result analysis_init(ages_plugin_ctx* ctx)
{
    ctx->analysis = ctx->host.create<Analysis>();
    if (!ctx->analysis) return AGES_ERR_OUT_OF_MEMORY;
    ctx->analysis->pool.init(ctx->host, AGES_AM_MAX_ANALYZERS);
    return AGES_OK;
}

void analysis_shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx->analysis) return;
    for (Analyzer* a : ctx->analysis->items) analyzer_free(ctx->host, a);
    ctx->host.destroy(ctx->analysis);
    ctx->analysis = nullptr;
}

ages_result analysis_save(ages_plugin_ctx* ctx, BlobWriter& writer)
{
    const Analysis& all = *ctx->analysis;
    writer.begin_chunk(kChunkAnalyzers, kAnalysisChunkVersion, AGES_CHUNK_REQUIRED);
    if (!all.pool.save(writer)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < all.pool.size(); ++i) writer.put(all.items[all.pool.index_at(i)]->desc);
    writer.end_chunk();
    return writer.ok() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result analysis_load_chunk(ages_plugin_ctx* ctx, BlobReader& reader, const ages_state_chunk& chunk)
{
    if (chunk.version != kAnalysisChunkVersion) return AGES_ERR_VERSION;
    Analysis& all = *ctx->analysis;
    ages_result r = all.pool.load(reader);
    for (uint32_t i = 0; r >= 0 && i < all.pool.size(); ++i) {
        const uint32_t slot = all.pool.index_at(i);
        ages_am_analyzer_desc saved = {}, desc = {};
        if ((r = reader.get(&saved)) < 0) break;
        if (slot >= AGES_AM_MAX_ANALYZERS || resolve(&saved, &desc) < 0) return AGES_ERR_CORRUPT_DATA;
        Analyzer* a = analyzer_new(ctx->host, desc);
        if (!a) return AGES_ERR_OUT_OF_MEMORY;
        a->id = all.pool.id_at(i);
        all.items[slot] = a;
    }
    return r; /* the caller resets the module on failure */
}

bool analyzer_level(const ages_plugin_ctx* ctx, ages_am_analyzer analyzer, float* out_level)
{
    const Analyzer* a = analyzer_find(ctx, analyzer);
    if (!a || a->desc.kind != AGES_AM_ANALYZER_METER) return false;
    float values[4 * (AGES_AM_MAX_CHANNELS + 1)];
    uint32_t sequence = 0;
    uint64_t frames = 0;
    if (!analyzer_snapshot(*a, values, a->values, &sequence, &frames) || !sequence) return false;
    const float level = values[a->values - 4u]; /* the overall row */
    *out_level = level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
    return true;
}

namespace api {

ages_result AGES_CALL analyzer_create(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc,
                                      ages_am_analyzer* out_analyzer)
{
    if (!ctx || !out_analyzer) return AGES_ERR_INVALID_ARG;
    out_analyzer->id = AGES_NULL_ID;
    ages_am_analyzer_desc resolved = {};
    const ages_result r = resolve(desc, &resolved);
    if (r < 0) return r;
    Analyzer* a = analyzer_new(ctx->host, resolved);
    if (!a) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->analysis->pool.alloc();
    if (id == AGES_NULL_ID) {
        analyzer_free(ctx->host, a);
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    a->id = id;
    __atomic_store_n(&ctx->analysis->items[HandlePool::index(id)], a, __ATOMIC_RELEASE);
    out_analyzer->id = id;
    return AGES_OK;
}

ages_result AGES_CALL analyzer_destroy(ages_plugin_ctx* ctx, ages_am_analyzer analyzer)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Analyzer* a = analyzer_find(ctx, analyzer);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    __atomic_store_n(&ctx->analysis->items[HandlePool::index(analyzer.id)], static_cast<Analyzer*>(nullptr),
                     __ATOMIC_RELEASE);
    ctx->analysis->pool.free(analyzer.id);
    analyzer_free(ctx->host, a);
    return AGES_OK;
}

ages_result AGES_CALL analyzer_push(ages_plugin_ctx* ctx, ages_am_analyzer analyzer, const float* interleaved,
                                    uint32_t frames)
{
    if (!ctx || (frames && !interleaved)) return AGES_ERR_INVALID_ARG;
    Analyzer* a = analyzer_find(ctx, analyzer);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    const size_t channels = a->desc.channels;
    while (frames) {
        const uint32_t room = a->hop - a->fill;
        const uint32_t take = frames < room ? frames : room;
        memcpy(a->pending + a->fill * channels, interleaved, take * channels * sizeof(float));
        interleaved += take * channels;
        frames -= take;
        a->fill += take;
        if (a->fill == a->hop) {
            analyzer_step(*a);
            a->fill = 0;
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL analyzer_read(ages_plugin_ctx* ctx, ages_am_analyzer analyzer, ages_am_analysis_info* out_info,
                                    float* values, uint32_t capacity)
{
    if (!ctx || !out_info || (capacity && !values)) return AGES_ERR_INVALID_ARG;
    const Analyzer* a = analyzer_find(ctx, analyzer);
    if (!a) return AGES_ERR_INVALID_HANDLE;
    uint32_t sequence = 0;
    uint64_t frames = 0;
    if (!analyzer_snapshot(*a, values, capacity, &sequence, &frames)) return AGES_ERR_STATE;
    *out_info = ages_am_analysis_info{};
    out_info->size = sizeof *out_info;
    out_info->version = 1;
    out_info->frames = frames;
    out_info->rows = a->rows;
    out_info->stride = a->stride;
    out_info->sequence = sequence;
    out_info->flags = sequence ? AGES_AM_ANALYSIS_FLAG_VALID : 0u;
    return capacity < a->values ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL analyze_offline(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc,
                                      const float* interleaved, uint64_t frames, float* values, uint64_t capacity,
                                      ages_am_offline_info* out_info)
{
    if (!ctx || !out_info || (frames && !interleaved)) return AGES_ERR_INVALID_ARG;
    ages_am_analyzer_desc resolved = {};
    const ages_result r = resolve(desc, &resolved);
    if (r < 0) return r;
    Analyzer* a = analyzer_new(ctx->host, resolved);
    if (!a) return AGES_ERR_OUT_OF_MEMORY;

    const uint64_t hops = frames / a->hop;
    const uint64_t first = (uint64_t(a->window) + a->hop - 1u) / a->hop; /* hops until the window is full */
    const uint64_t windows = hops >= first ? hops - first + 1u : 0u;
    const uint64_t entries = windows >= a->after ? (windows - a->after) / a->every + 1u : 0u;
    ages_result result = entries > UINT32_MAX ? AGES_ERR_INVALID_ARG : AGES_OK;
    *out_info = ages_am_offline_info{};
    out_info->size = sizeof *out_info;
    out_info->version = 1;
    out_info->entries = uint32_t(entries);
    out_info->rows = a->rows;
    out_info->stride = a->stride;
    out_info->entry_seconds = double(a->hop) * double(a->every) / double(resolved.sample_rate);
    /* The middle of the span the first result covers. */
    const double span = double(a->after - 1u) * double(a->hop) + double(a->window);
    out_info->first_time =
        (double((first + a->after - 1u) * a->hop) - span * 0.5) / double(resolved.sample_rate);
    if (resolved.kind == AGES_AM_ANALYZER_ONSET) /* 5.9 places the onset between the quiet and the loud window */
        out_info->first_time = (double(a->window) * 1.5 - double(kOnsetLag * a->hop)) * 0.5 / double(resolved.sample_rate);
    out_info->values_needed = entries * a->values;
    if (result == AGES_OK && (!values || capacity < out_info->values_needed)) result = AGES_ERR_BUFFER_TOO_SMALL;
    if (result == AGES_OK) {
        const size_t channels = resolved.channels;
        for (uint64_t hop = 0; hop < hops; ++hop) {
            memcpy(a->pending, interleaved + hop * a->hop * channels, a->hop * channels * sizeof(float));
            if (!analyzer_step(*a)) continue;
            memcpy(values, a->current, size_t(a->values) * sizeof(float));
            values += a->values;
        }
        if (resolved.kind == AGES_AM_ANALYZER_ONSET)
            onset_pick(a->onset, values - size_t(entries) * a->values, uint32_t(entries));
    }
    analyzer_free(ctx->host, a);
    return result;
}

}  // namespace api
}  // namespace am
}  // namespace ages
