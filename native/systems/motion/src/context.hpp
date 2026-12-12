// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ages_motion library context and the helpers every part of it uses.
#ifndef AGES_MOTION_CONTEXT_HPP
#define AGES_MOTION_CONTEXT_HPP

#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include "ages/animcore/registry.hpp"
#include "ages/animcore/scratch.hpp"
#include "ages/animcore/space.hpp"
#include "ages/core/array.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"

namespace ages {
namespace motion {

// Instances of one kind: ids from a HandlePool, objects by slot index.
// T has `void release(ages_plugin_ctx&)`, which frees what it owns.
template <class T>
struct InstanceTable {
    HandlePool pool;
    Array<T*> items;

    void init(Host host)
    {
        pool.init(host);
        items.init(host);
    }
    T* find(uint64_t id) const { return pool.valid(id) ? items[HandlePool::index(id)] : nullptr; }

    // Takes ownership of `item`; 0 on failure (the caller still owns it).
    uint64_t add(T* item)
    {
        const uint64_t id = pool.alloc();
        if (!id) return 0;
        const uint32_t slot = HandlePool::index(id);
        if (slot >= items.size() && !items.resize(slot + 1)) {
            pool.free(id);
            return 0;
        }
        items[slot] = item;
        return id;
    }
    bool remove(ages_plugin_ctx& ctx, Host host, uint64_t id)
    {
        T* item = find(id);
        if (!item) return false;
        item->release(ctx);
        host.destroy(item);
        items[HandlePool::index(id)] = nullptr;
        pool.free(id);
        return true;
    }
    void clear(ages_plugin_ctx& ctx, Host host)
    {
        for (uint32_t i = 0; i < items.size(); ++i) {
            if (!items[i]) continue;
            items[i]->release(ctx);
            host.destroy(items[i]);
            items[i] = nullptr;
        }
        items.clear();
        pool.clear();
    }
};

struct Inertializer;
struct MmCharacter;
struct Warper;
struct PoseWarper;

}  // namespace motion
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::anim::Space space;
    ages::anim::Registry registry;
    ages::anim::Scratch scratch;
    ages::motion::InstanceTable<ages::motion::Inertializer> inertializers;
    ages::motion::InstanceTable<ages::motion::MmCharacter> characters;
    ages::motion::InstanceTable<ages::motion::Warper> warpers;
    ages::motion::InstanceTable<ages::motion::PoseWarper> pose_warpers;
};

#endif
