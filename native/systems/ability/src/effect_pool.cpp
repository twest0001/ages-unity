// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include <stddef.h>
#include <stdint.h>

#include "iface_effects.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kBlock = 32;
// Each effect starts a cache line, so its hot first line (see ActiveEffect) is
// one line. The block is aligned here rather than by the host, which may not
// honour alignments above 16.
constexpr size_t kLine = 64;
constexpr size_t kStride = (sizeof(ActiveEffect) + kLine - 1) & ~(kLine - 1);

ActiveEffect* block_effect(void* raw, uint32_t i)
{
    const uintptr_t first = (reinterpret_cast<uintptr_t>(raw) + kLine - 1) & ~uintptr_t(kLine - 1);
    return reinterpret_cast<ActiveEffect*>(first + i * kStride);
}

}  // namespace

ActiveEffect* effect_pool_take(World& w)
{
    if (w.spare_effects.empty()) {
        // Room for every effect first, so that giving one back cannot fail.
        if (!w.spare_effects.reserve((w.effect_blocks.size() + 1) * kBlock)) return nullptr;
        void* raw = w.host.alloc_bytes(kBlock * kStride + kLine, alignof(ActiveEffect), AGES_MEM_STATE);
        if (!raw || !w.effect_blocks.push(raw)) {
            w.host.free(raw);
            return nullptr;
        }
        for (uint32_t i = kBlock; i-- > 0;) w.spare_effects.push(::new (block_effect(raw, i)) ActiveEffect(w.host));
    }
    ActiveEffect* e = w.spare_effects.back();
    w.spare_effects.pop();
    return e;
}

void effect_pool_give(World& w, ActiveEffect* e)
{
    Array<uint32_t> data(w.host);
    Array<uint64_t> children(w.host), grants(w.host);
    data.swap(e->data);
    children.swap(e->children);
    grants.swap(e->grants);
    e->~ActiveEffect();
    ::new (e) ActiveEffect(w.host);  // every field back to its default
    data.clear();
    children.clear();
    grants.clear();
    e->data.swap(data);
    e->children.swap(children);
    e->grants.swap(grants);
    w.spare_effects.push(e);
}

void effect_pool_destroy(World& w)
{
    for (void* raw : w.effect_blocks) {
        for (uint32_t i = 0; i < kBlock; ++i) block_effect(raw, i)->~ActiveEffect();
        w.host.free(raw);
    }
    w.effect_blocks.clear();
    w.spare_effects.clear();
}

}  // namespace ab
}  // namespace ages
