// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/buffers.hpp"

#include <string.h>

namespace ages {
namespace ag {
namespace {

constexpr uint32_t kSlots = AGES_AG_MAX_BUFFERS * 2u; // a power of two
constexpr uint32_t kEmpty = 0, kLive = 1, kRetiring = 2, kDead = 3;
constexpr uint64_t kMaxSampleBytes = 1ull << 36;

uint32_t hash_id(uint64_t id)
{
    id ^= id >> 33;
    id *= 0xFF51AFD7ED558CCDull;
    id ^= id >> 33;
    return (uint32_t)id;
}

} // namespace

bool BufferRegistry::init(Host host)
{
    host_ = host;
    entries_ = host.alloc<Entry>(kSlots, AGES_MEM_STATE);
    if (!entries_) return false;
    memset(entries_, 0, sizeof(Entry) * kSlots);
    max_probe_ = 0;
    live_ = 0;
    return true;
}

void BufferRegistry::shutdown()
{
    if (!entries_) return;
    for (uint32_t i = 0; i < kSlots; ++i)
        if (entries_[i].state == kLive) free_data(entries_[i]);
    host_.free(entries_);
    entries_ = nullptr;
}

void BufferRegistry::free_data(Entry& e)
{
    host_.free(e.owned);
    host_.free(e.cues);
    e.owned = nullptr;
    e.cues = nullptr;
}

int32_t BufferRegistry::find(uint64_t id) const
{
    const uint32_t limit = __atomic_load_n(&max_probe_, __ATOMIC_ACQUIRE);
    const uint32_t h = hash_id(id);
    for (uint32_t d = 0; d <= limit; ++d) {
        const uint32_t i = (h + d) & (kSlots - 1);
        const uint32_t s = __atomic_load_n(&entries_[i].state, __ATOMIC_ACQUIRE);
        if (s == kEmpty) break;
        if (s == kLive && __atomic_load_n(&entries_[i].id, __ATOMIC_RELAXED) == id) return (int32_t)i;
    }
    return -1;
}

ages_result BufferRegistry::register_buffer(uint64_t id, const ages_ag_buffer_desc* desc)
{
    if (!id || !desc) return AGES_ERR_INVALID_ARG;
    if (desc->size < sizeof(ages_ag_buffer_desc) || desc->version < 1) return AGES_ERR_INVALID_ARG;
    if (!desc->frames || !desc->frame_count) return AGES_ERR_INVALID_ARG;
    if (desc->channels < 1 || desc->channels > AGES_AG_MAX_CHANNELS) return AGES_ERR_INVALID_ARG;
    if (desc->sample_rate < 1 || desc->sample_rate > AGES_AG_MAX_SAMPLE_RATE) return AGES_ERR_INVALID_ARG;
    if (desc->format != AGES_AG_PCM_F32 && desc->format != AGES_AG_PCM_S16) return AGES_ERR_INVALID_ARG;
    if (desc->flags & ~AGES_AG_REGISTER_RETAIN) return AGES_ERR_INVALID_ARG;
    if (desc->cue_count && !desc->cues) return AGES_ERR_INVALID_ARG;
    if (desc->cue_count > (1u << 20)) return AGES_ERR_INVALID_ARG;

    const uint64_t sample_bytes = desc->format == AGES_AG_PCM_F32 ? 4 : 2;
    if (desc->frame_count > kMaxSampleBytes / (sample_bytes * desc->channels)) return AGES_ERR_INVALID_ARG;
    const uint64_t bytes = desc->frame_count * desc->channels * sample_bytes;
    if ((uintptr_t)desc->frames % sample_bytes) return AGES_ERR_INVALID_ARG;

    int32_t at = find(id);
    if (at >= 0 && __atomic_load_n(&entries_[at].uses, __ATOMIC_SEQ_CST)) return AGES_ERR_STATE;
    if (at < 0 && live_ >= AGES_AG_MAX_BUFFERS) return AGES_ERR_OUT_OF_MEMORY;

    void* owned = nullptr;
    ages_ag_cue* cues = nullptr;
    if (!(desc->flags & AGES_AG_REGISTER_RETAIN)) {
        owned = host_.alloc_bytes(bytes, 16, AGES_MEM_ASSET);
        if (!owned) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(owned, desc->frames, (size_t)bytes);
    }
    if (desc->cue_count) {
        cues = host_.alloc<ages_ag_cue>(desc->cue_count, AGES_MEM_ASSET);
        if (!cues) {
            host_.free(owned);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(cues, desc->cues, sizeof(ages_ag_cue) * desc->cue_count);
    }

    uint32_t distance = 0;
    const uint32_t h = hash_id(id);
    if (at >= 0) {
        Entry& e = entries_[at];
        __atomic_store_n(&e.state, kRetiring, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&e.uses, __ATOMIC_SEQ_CST)) { // a player took it meanwhile
            __atomic_store_n(&e.state, kLive, __ATOMIC_SEQ_CST);
            host_.free(owned);
            host_.free(cues);
            return AGES_ERR_STATE;
        }
        free_data(e);
    } else {
        // First empty or dead slot; one is always free (the table is at most half full).
        // A dead slot a late reader still counts on stays unused until it lets go.
        for (;; ++distance) {
            const uint32_t i = (h + distance) & (kSlots - 1);
            const uint32_t s = __atomic_load_n(&entries_[i].state, __ATOMIC_RELAXED);
            if ((s == kEmpty || s == kDead) && !__atomic_load_n(&entries_[i].uses, __ATOMIC_SEQ_CST)) {
                at = (int32_t)i;
                break;
            }
        }
        ++live_;
    }

    Entry& e = entries_[at];
    e.owned = owned;
    e.cues = cues;
    e.view.frames = owned ? owned : desc->frames;
    e.view.frame_count = desc->frame_count;
    e.view.channels = desc->channels;
    e.view.sample_rate = desc->sample_rate;
    e.view.format = desc->format;
    e.view.cue_count = desc->cue_count;
    e.view.cues = cues;
    __atomic_store_n(&e.id, id, __ATOMIC_RELAXED);
    if (distance > __atomic_load_n(&max_probe_, __ATOMIC_RELAXED))
        __atomic_store_n(&max_probe_, distance, __ATOMIC_RELEASE);
    __atomic_store_n(&e.state, kLive, __ATOMIC_SEQ_CST);
    return AGES_OK;
}

ages_result BufferRegistry::unregister_buffer(uint64_t id)
{
    const int32_t at = id ? find(id) : -1;
    if (at < 0) return AGES_ERR_NOT_FOUND;
    Entry& e = entries_[at];
    if (__atomic_load_n(&e.uses, __ATOMIC_SEQ_CST)) return AGES_ERR_STATE;
    __atomic_store_n(&e.state, kRetiring, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&e.uses, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&e.state, kLive, __ATOMIC_SEQ_CST);
        return AGES_ERR_STATE;
    }
    free_data(e);
    __atomic_store_n(&e.state, kDead, __ATOMIC_SEQ_CST);
    --live_;
    return AGES_OK;
}

bool BufferRegistry::acquire(uint64_t id, PcmView* out)
{
    const int32_t at = id ? find(id) : -1;
    if (at < 0) return false;
    Entry& e = entries_[at];
    // Count first, then check again: unregister reads the count after leaving kLive.
    __atomic_add_fetch(&e.uses, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&e.state, __ATOMIC_SEQ_CST) != kLive || __atomic_load_n(&e.id, __ATOMIC_RELAXED) != id) {
        __atomic_sub_fetch(&e.uses, 1, __ATOMIC_SEQ_CST);
        return false;
    }
    if (out) *out = e.view;
    return true;
}

void BufferRegistry::release(uint64_t id)
{
    const int32_t at = id ? find(id) : -1;
    if (at >= 0) __atomic_sub_fetch(&entries_[at].uses, 1, __ATOMIC_SEQ_CST);
}

uint32_t BufferRegistry::use_count(uint64_t id) const
{
    const int32_t at = id ? find(id) : -1;
    return at < 0 ? 0 : __atomic_load_n(&entries_[at].uses, __ATOMIC_SEQ_CST);
}

} // namespace ag
} // namespace ages
