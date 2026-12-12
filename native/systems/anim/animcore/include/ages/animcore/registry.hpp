// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Registry: asset id -> blob, for one library context. Skeleton, clip and mask
// blobs are validated here; other kinds by a validator the library adds.
//
// add/remove are MAIN-only. Lookups are safe from any thread while no add or
// remove runs. Pointers to Asset records are invalidated by add and remove;
// views and blob pointers stay valid until that asset is removed.
#ifndef AGES_ANIMCORE_REGISTRY_HPP
#define AGES_ANIMCORE_REGISTRY_HPP

#include <stdint.h>

#include "ages/animcore/clip.hpp"
#include "ages/animcore/skeleton.hpp"
#include "ages/core/array.hpp"
#include "ages/core/hash_map.hpp"

namespace ages {
namespace anim {

struct Asset {
    ages_asset_id id;
    uint32_t magic;          // AGES_ASSET_*
    uint32_t version;
    const uint8_t* blob;     // 16-byte aligned
    uint64_t size;
    uint64_t content_hash;
    uint32_t ref_count;
    uint32_t owned;          // 1 = copied by the registry
    void* view;              // the parsed Skeleton/Clip/MaskView (private to the registry)
    void* attachment;        // per-asset runtime data of the owning library
    void (*detach)(void* user, void* attachment);
    void* detach_user;
};

class Registry {
public:
    // Validates a blob of a kind the library defines; the header has been checked.
    // May look up referenced assets (find_by_hash); a missing reference is
    // AGES_ERR_NOT_FOUND.
    using ValidateFn = ages_result (*)(void* user, const Registry& registry, const void* blob, uint64_t size);
    using DetachFn = void (*)(void* user, void* attachment);

    Registry() = default;
    ~Registry() { clear(); }
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    void init(Host host);
    void clear();  // removes everything, ignoring reference counts (shutdown)

    // Adds a library-defined kind (blob version `version`). At most 8.
    bool add_kind(uint32_t magic, uint32_t version, ValidateFn validate, void* user);

    // asset_register semantics (AGES_ASSET_REG_*). With RETAIN the pointer must
    // be 16-byte aligned and stay unchanged until remove. A clip or mask needs
    // its skeleton (by content hash) already registered, else NOT_FOUND.
    ages_result add(ages_asset_id id, const void* blob, uint64_t size, uint32_t flags);
    // STATE while ref_count > 0; NOT_FOUND for an unknown id.
    ages_result remove(ages_asset_id id);
    ages_result info(ages_asset_id id, ages_asset_info* out) const;

    const Asset* find(ages_asset_id id) const;
    // The registered asset of that kind and content hash (lowest id), or null.
    const Asset* find_by_hash(uint32_t magic, uint64_t content_hash) const;
    // Typed lookups; false if the id is unknown or of another kind.
    bool skeleton(ages_asset_id id, SkeletonView* out) const;
    bool clip(ages_asset_id id, ClipView* out) const;
    bool mask(ages_asset_id id, MaskView* out) const;

    bool add_ref(ages_asset_id id);
    void release(ages_asset_id id);
    // Replaces any attachment (detaching the old one). Detached on remove/clear.
    bool attach(ages_asset_id id, void* attachment, DetachFn detach, void* user);
    void* attachment(ages_asset_id id) const;

    // Deterministic iteration in id order.
    uint32_t count() const { return assets_.size(); }
    const Asset& at(uint32_t i) const { return assets_[i]; }

private:
    struct Kind {
        uint32_t magic;
        uint32_t version;
        ValidateFn validate;
        void* user;
    };
    ages_result validate(uint32_t magic, const void* blob, uint64_t size) const;
    uint32_t lower_bound(ages_asset_id id) const;
    void drop(Asset& a);

    Host host_;
    Array<Asset> assets_;  // sorted by id
    Kind kinds_[8] = {};
    uint32_t kind_count_ = 0;
};

}  // namespace anim
}  // namespace ages

#endif
