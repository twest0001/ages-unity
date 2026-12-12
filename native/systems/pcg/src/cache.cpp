// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The result cache (DESIGN.md section 8): LRU over task outputs with a byte
// budget. Entries hold references, so evicting never frees data still in use.
#include "src/internal.hpp"

namespace ages {
namespace pcg {

uint32_t Cache::lower_bound(uint64_t key) const
{
    uint32_t lo = 0, hi = entries.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (entries[mid]->key < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

void Cache::unlink(CacheEntry* e)
{
    if (e->prev) e->prev->next = e->next;
    else head = e->next;
    if (e->next) e->next->prev = e->prev;
    else tail = e->prev;
    e->prev = e->next = nullptr;
}

void Cache::push_front(CacheEntry* e)
{
    e->next = head;
    if (head) head->prev = e;
    head = e;
    if (!tail) tail = e;
}

void Cache::remove(CacheEntry* e)
{
    unlink(e);
    const uint32_t at = lower_bound(e->key);
    if (at < entries.size() && entries[at] == e) entries.remove_at(at);
    bytes -= e->bytes;
    for (const Published& p : e->outputs) data_release(p.data, host);
    for (SpawnBlock* b : e->spawns) spawn_release(b);
    host.destroy(e);
}

CacheEntry* Cache::find(uint64_t key)
{
    const uint32_t at = lower_bound(key);
    if (at >= entries.size() || entries[at]->key != key) return nullptr;
    CacheEntry* e = entries[at];
    unlink(e);
    push_front(e);
    return e;
}

void Cache::store(uint64_t key, const ages::Array<Published>& outputs, uint64_t inactive_mask,
                  const ages::Array<SpawnBlock*>& spawns)
{
    if (CacheEntry* old = find(key)) remove(old);
    CacheEntry* e = host.create<CacheEntry>(host);
    if (!e) return;
    e->key = key;
    e->inactive_mask = inactive_mask;
    if (!e->outputs.append(outputs.data(), outputs.size()) || !e->spawns.append(spawns.data(), spawns.size()) ||
        !entries.reserve(entries.size() + 1)) {
        host.destroy(e);
        return;
    }
    e->bytes = sizeof *e + outputs.size() * sizeof(Published);
    for (const Published& p : e->outputs) {
        data_retain(p.data);
        if (p.data->vt->memory_bytes) e->bytes += p.data->vt->memory_bytes(p.data);
    }
    for (SpawnBlock* b : e->spawns) {
        spawn_retain(b);
        e->bytes += b->memory_bytes();
    }
    entries.insert(lower_bound(key), e);
    push_front(e);
    bytes += e->bytes;
    while (bytes > budget && tail) remove(tail);
}

void Cache::clear()
{
    while (tail) remove(tail);
    bytes = 0;
}

}  // namespace pcg
}  // namespace ages
