// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The sample and instrument registries (MAIN), and their hold counts.
#include <math.h>
#include <string.h>

#include "src/bank.hpp"

namespace ages {
namespace mus {

struct Bank {
    explicit Bank(Host h) : host(h)
    {
        samples.init(h);
        instruments.init(h);
    }
    Host host;
    Array<Sample*> samples;
    Array<Instrument*> instruments;
};

namespace {

constexpr uint64_t kMaxSampleFrames = 1ull << 28;

template <class T>
uint32_t find_index(const Array<T*>& list, uint64_t id)
{
    for (uint32_t i = 0; i < list.size(); ++i)
        if (list[i]->id == id) return i;
    return AGES_MUS_NONE;
}

template <class T>
bool held(const T* asset)
{
    return __atomic_load_n(&asset->holds, __ATOMIC_ACQUIRE) != 0;
}

void hold(const Sample* s) { __atomic_add_fetch(&const_cast<Sample*>(s)->holds, 1u, __ATOMIC_RELAXED); }

void free_sample(Bank& bank, Sample* s)
{
    bank.host.free(s->owned);
    bank.host.free(s);
}

void free_instrument(Bank& bank, Instrument* in)
{
    for (uint32_t z = 0; z < in->desc.zone_count; ++z) bank_sample_release(&bank, in->samples[z]);
    bank.host.free(in->zones);
    bank.host.free(in->samples);
    bank.host.free(in);
}

bool finite_all(const float* values, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!isfinite(values[i])) return false;
    return true;
}

bool valid_adsr(const ages_mus_adsr& a)
{
    const float v[] = {a.attack, a.decay, a.sustain, a.release, a.attack_curve, a.decay_curve, a.release_curve, a.depth};
    return finite_all(v, 8) && a.attack >= 0.0f && a.decay >= 0.0f && a.release >= 0.0f && a.sustain >= 0.0f &&
           a.sustain <= 1.0f && a.attack_curve >= -1.0f && a.attack_curve <= 1.0f && a.decay_curve >= -1.0f &&
           a.decay_curve <= 1.0f && a.release_curve >= -1.0f && a.release_curve <= 1.0f;
}

bool valid_zone(const ages_mus_zone& z, const Sample& s)
{
    const float v[] = {z.gain_db, z.pan, z.fine_tune_cents, z.random_weight, z.original_bpm};
    const uint64_t end = z.end_frame ? z.end_frame : s.frame_count;
    return finite_all(v, 5) && z.root_note >= 0 && z.root_note <= 127 && z.min_note >= 0 &&
           z.min_note <= z.max_note && z.max_note <= 127 && z.min_velocity >= 0 &&
           z.min_velocity <= z.max_velocity && z.max_velocity <= 127 && z.random_weight >= 0.0f &&
           end <= s.frame_count && z.start_frame < end &&
           (!(z.flags & AGES_MUS_ZONE_LOOP) || (z.loop_start < z.loop_end && z.loop_end <= end)) &&
           (!(z.flags & AGES_MUS_ZONE_ADSR_OVERRIDE) || valid_adsr(z.adsr));
}

}  // namespace

Bank* bank_create(const ages_host_api* host) { return Host(host).create<Bank>(Host(host)); }

void bank_destroy(Bank* bank)
{
    if (!bank) return;
    for (Instrument* i : bank->instruments) free_instrument(*bank, i);
    for (Sample* s : bank->samples) free_sample(*bank, s);
    const Host host = bank->host;
    host.destroy(bank);
}

ages_result bank_sample_register(Bank* bank, uint64_t id, const ages_mus_sample_desc* d)
{
    if (!bank || !d || d->size < sizeof *d || d->version < AGES_MUS_SAMPLE_DESC_VERSION || id == 0 || !d->frames ||
        d->frame_count == 0 || d->frame_count > kMaxSampleFrames || d->channels < 1 || d->channels > 2 ||
        d->sample_rate < AGES_MUS_MIN_SAMPLE_RATE || d->sample_rate > AGES_MUS_MAX_SAMPLE_RATE ||
        (d->format != AGES_MUS_PCM_F32 && d->format != AGES_MUS_PCM_S16))
        return AGES_ERR_INVALID_ARG;
    const uint32_t at = find_index(bank->samples, id);
    if (at != AGES_MUS_NONE && held(bank->samples[at])) return AGES_ERR_STATE;
    if (at == AGES_MUS_NONE && bank->samples.size() >= AGES_MUS_MAX_SAMPLES) return AGES_ERR_OUT_OF_MEMORY;

    Sample* s = static_cast<Sample*>(bank->host.alloc_bytes(sizeof(Sample), 16));
    if (!s) return AGES_ERR_OUT_OF_MEMORY;
    *s = Sample{id, 0, d->frames, nullptr, d->frame_count, d->channels, d->sample_rate, d->format};
    if (!(d->flags & AGES_MUS_REGISTER_RETAIN)) {
        const uint64_t bytes = d->frame_count * d->channels * (d->format == AGES_MUS_PCM_S16 ? 2u : 4u);
        s->owned = bank->host.alloc_bytes(bytes, 16);
        if (!s->owned) {
            bank->host.free(s);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(s->owned, d->frames, (size_t)bytes);
        s->frames = s->owned;
    }
    if (at != AGES_MUS_NONE) {
        free_sample(*bank, bank->samples[at]);
        bank->samples[at] = s;
    } else if (!bank->samples.push(s)) {
        free_sample(*bank, s);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result bank_sample_unregister(Bank* bank, uint64_t id)
{
    const uint32_t at = find_index(bank->samples, id);
    if (at == AGES_MUS_NONE) return AGES_ERR_NOT_FOUND;
    if (held(bank->samples[at])) return AGES_ERR_STATE;
    free_sample(*bank, bank->samples[at]);
    bank->samples.remove_swap(at);
    return AGES_OK;
}

ages_result bank_instrument_register(Bank* bank, uint64_t id, const ages_mus_instrument_desc* d)
{
    if (!bank || !d || d->size < sizeof *d || d->version < AGES_MUS_INSTRUMENT_DESC_VERSION || id == 0 ||
        d->zone_count > AGES_MUS_MAX_ZONES || (d->zone_count && !d->zones) ||
        d->select_mode < AGES_MUS_SELECT_LAYERS || d->select_mode > AGES_MUS_SELECT_CYCLE)
        return AGES_ERR_INVALID_ARG;
    const float v[] = {d->volume_db, d->pan, d->bend_down_cents, d->bend_up_cents, d->fine_tune_cents,
                       d->start_offset_ms, d->filter.freq, d->filter.q, d->filter.gain_db, d->lfo[0].freq,
                       d->lfo[0].depth, d->lfo[0].initial_phase, d->lfo[1].freq, d->lfo[1].depth,
                       d->lfo[1].initial_phase};
    if (!finite_all(v, 15) || !valid_adsr(d->adsr[0]) || !valid_adsr(d->adsr[1]) || d->start_offset_ms < 0.0f)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t z = 0; z < d->zone_count; ++z) {
        const Sample* s = bank_find_sample(bank, d->zones[z].sample_id);
        if (!s) return AGES_ERR_NOT_FOUND;
        if (!valid_zone(d->zones[z], *s)) return AGES_ERR_INVALID_ARG;
    }
    const uint32_t at = find_index(bank->instruments, id);
    if (at != AGES_MUS_NONE && held(bank->instruments[at])) return AGES_ERR_STATE;
    if (at == AGES_MUS_NONE && bank->instruments.size() >= AGES_MUS_MAX_INSTRUMENTS) return AGES_ERR_OUT_OF_MEMORY;

    Instrument* in = static_cast<Instrument*>(bank->host.alloc_bytes(sizeof(Instrument), 16));
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t n = d->zone_count;
    in->id = id;
    in->holds = 0;
    in->desc = *d;
    in->desc.zone_count = 0;  // until the samples are held
    in->desc.zones = nullptr;
    in->zones = static_cast<ages_mus_zone*>(bank->host.alloc_bytes((n ? n : 1u) * sizeof(ages_mus_zone), 16));
    in->samples = static_cast<const Sample**>(bank->host.alloc_bytes((n ? n : 1u) * sizeof(Sample*), 16));
    if (!in->zones || !in->samples) {
        free_instrument(*bank, in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t z = 0; z < n; ++z) {
        in->zones[z] = d->zones[z];
        in->samples[z] = bank_find_sample(bank, d->zones[z].sample_id);
        hold(in->samples[z]);
    }
    in->desc.zone_count = n;
    if (at != AGES_MUS_NONE) {
        free_instrument(*bank, bank->instruments[at]);
        bank->instruments[at] = in;
    } else if (!bank->instruments.push(in)) {
        free_instrument(*bank, in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result bank_instrument_unregister(Bank* bank, uint64_t id)
{
    const uint32_t at = find_index(bank->instruments, id);
    if (at == AGES_MUS_NONE) return AGES_ERR_NOT_FOUND;
    if (held(bank->instruments[at])) return AGES_ERR_STATE;
    free_instrument(*bank, bank->instruments[at]);
    bank->instruments.remove_swap(at);
    return AGES_OK;
}

const Instrument* bank_find_instrument(const Bank* bank, uint64_t id)
{
    const uint32_t at = find_index(bank->instruments, id);
    return at == AGES_MUS_NONE ? nullptr : bank->instruments[at];
}
const Sample* bank_find_sample(const Bank* bank, uint64_t id)
{
    const uint32_t at = find_index(bank->samples, id);
    return at == AGES_MUS_NONE ? nullptr : bank->samples[at];
}

const Instrument* bank_instrument_acquire(Bank* bank, uint64_t id)
{
    const Instrument* in = bank_find_instrument(bank, id);
    if (in) __atomic_add_fetch(&const_cast<Instrument*>(in)->holds, 1u, __ATOMIC_RELAXED);
    return in;
}
void bank_instrument_release(Bank*, const Instrument* in)
{
    if (in) __atomic_sub_fetch(&const_cast<Instrument*>(in)->holds, 1u, __ATOMIC_RELEASE);
}
const Sample* bank_sample_acquire(Bank* bank, uint64_t id)
{
    const Sample* s = bank_find_sample(bank, id);
    if (s) hold(s);
    return s;
}
void bank_sample_release(Bank*, const Sample* s)
{
    if (s) __atomic_sub_fetch(&const_cast<Sample*>(s)->holds, 1u, __ATOMIC_RELEASE);
}
uint64_t bank_instrument_id(const Instrument* in) { return in ? in->id : 0; }
uint64_t bank_sample_id(const Sample* s) { return s ? s->id : 0; }

}  // namespace mus
}  // namespace ages
