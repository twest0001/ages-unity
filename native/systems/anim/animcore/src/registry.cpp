// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/registry.hpp"

#include <string.h>

#include "ages/animcore/asset_blob.hpp"

namespace ages {
namespace anim {
namespace {

template <class View>
bool copy_view(const Asset* a, uint32_t magic, View* out)
{
    if (!a || a->magic != magic || !out) return false;
    *out = *static_cast<const View*>(a->view);
    return true;
}

}  // namespace

void Registry::init(Host host)
{
    clear();
    host_ = host;
    assets_.init(host, AGES_MEM_STATE);
    kind_count_ = 0;
}

void Registry::drop(Asset& a)
{
    if (a.detach && a.attachment) a.detach(a.detach_user, a.attachment);
    if (a.view) host_.free(a.view);
    if (a.owned) host_.free(const_cast<uint8_t*>(a.blob));
}

void Registry::clear()
{
    for (uint32_t i = 0; i < assets_.size(); ++i) drop(assets_[i]);
    assets_.reset();
}

bool Registry::add_kind(uint32_t magic, uint32_t version, ValidateFn validate, void* user)
{
    if (!validate || kind_count_ >= 8) return false;
    kinds_[kind_count_++] = Kind{magic, version, validate, user};
    return true;
}

uint32_t Registry::lower_bound(ages_asset_id id) const
{
    uint32_t lo = 0, hi = assets_.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (assets_[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

const Asset* Registry::find(ages_asset_id id) const
{
    const uint32_t i = lower_bound(id);
    return i < assets_.size() && assets_[i].id == id ? &assets_[i] : nullptr;
}

const Asset* Registry::find_by_hash(uint32_t magic, uint64_t content_hash) const
{
    for (uint32_t i = 0; i < assets_.size(); ++i)
        if (assets_[i].magic == magic && assets_[i].content_hash == content_hash) return &assets_[i];
    return nullptr;
}

ages_result Registry::add(ages_asset_id id, const void* blob, uint64_t size, uint32_t flags)
{
    if (id == 0 || !blob || (flags != AGES_ASSET_REG_COPY && flags != AGES_ASSET_REG_RETAIN))
        return AGES_ERR_INVALID_ARG;
    if (find(id)) return AGES_ERR_STATE;
    if (size < sizeof(ages_asset_header) || size > kMaxAssetSize) return AGES_ERR_CORRUPT_DATA;
    if (flags == AGES_ASSET_REG_RETAIN && reinterpret_cast<uintptr_t>(blob) % kAssetAlign != 0)
        return AGES_ERR_INVALID_ARG;
    if (!assets_.reserve(assets_.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;

    Asset a = {};
    a.id = id;
    a.size = size;
    if (flags == AGES_ASSET_REG_COPY) {
        uint8_t* copy = static_cast<uint8_t*>(host_.alloc_bytes(size, kAssetAlign, AGES_MEM_ASSET));
        if (!copy) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(copy, blob, size_t(size));
        a.blob = copy;
        a.owned = 1;
    } else {
        a.blob = static_cast<const uint8_t*>(blob);
    }
    ages_asset_header header;
    memcpy(&header, a.blob, sizeof header);
    a.magic = header.magic;
    a.version = header.version;
    a.content_hash = header.content_hash;

    ages_result result = AGES_ERR_CORRUPT_DATA;
    switch (header.magic) {
    case AGES_ASSET_SKELETON: {
        SkeletonView view;
        result = skeleton_open(a.blob, size, &view);
        if (result >= 0) {
            a.view = host_.create<SkeletonView>(view);
            if (!a.view) result = AGES_ERR_OUT_OF_MEMORY;
        }
        break;
    }
    case AGES_ASSET_CLIP: {
        ClipView view;
        result = clip_open(a.blob, size, &view);
        if (result >= 0) {
            const Asset* skel = find_by_hash(AGES_ASSET_SKELETON, view.skeleton_hash);
            if (!skel) result = AGES_ERR_NOT_FOUND;
            else if (static_cast<const SkeletonView*>(skel->view)->bone_count != view.track_count)
                result = AGES_ERR_CORRUPT_DATA;
            else if (!(a.view = host_.create<ClipView>(view))) result = AGES_ERR_OUT_OF_MEMORY;
        }
        break;
    }
    case AGES_ASSET_MASK: {
        MaskView view;
        result = mask_open(a.blob, size, &view);
        if (result >= 0) {
            const Asset* skel = find_by_hash(AGES_ASSET_SKELETON, view.skeleton_hash);
            if (!skel) result = AGES_ERR_NOT_FOUND;
            else if (static_cast<const SkeletonView*>(skel->view)->bone_count != view.bone_count)
                result = AGES_ERR_CORRUPT_DATA;
            else if (!(a.view = host_.create<MaskView>(view))) result = AGES_ERR_OUT_OF_MEMORY;
        }
        break;
    }
    default:
        result = validate(header.magic, a.blob, size);
        break;
    }
    if (result < 0) {
        drop(a);
        return result;
    }
    assets_.insert(lower_bound(id), a);  // capacity reserved above
    return AGES_OK;
}

ages_result Registry::validate(uint32_t magic, const void* blob, uint64_t size) const
{
    for (uint32_t i = 0; i < kind_count_; ++i) {
        if (kinds_[i].magic != magic) continue;
        const ages_result header = asset_check(blob, size, magic, kinds_[i].version);
        return header < 0 ? header : kinds_[i].validate(kinds_[i].user, *this, blob, size);
    }
    return AGES_ERR_CORRUPT_DATA;
}

ages_result Registry::remove(ages_asset_id id)
{
    const uint32_t i = lower_bound(id);
    if (i >= assets_.size() || assets_[i].id != id) return AGES_ERR_NOT_FOUND;
    if (assets_[i].ref_count) return AGES_ERR_STATE;
    drop(assets_[i]);
    assets_.remove_at(i);
    return AGES_OK;
}

ages_result Registry::info(ages_asset_id id, ages_asset_info* out) const
{
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    if (out->version != AGES_ASSET_INFO_VERSION) return AGES_ERR_VERSION;
    const Asset* a = find(id);
    if (!a) return AGES_ERR_NOT_FOUND;
    out->magic = a->magic;
    out->asset_version = a->version;
    out->content_hash = a->content_hash;
    out->total_size = a->size;
    out->ref_count = a->ref_count;
    out->_pad0 = 0;
    return AGES_OK;
}

bool Registry::skeleton(ages_asset_id id, SkeletonView* out) const { return copy_view(find(id), AGES_ASSET_SKELETON, out); }
bool Registry::clip(ages_asset_id id, ClipView* out) const { return copy_view(find(id), AGES_ASSET_CLIP, out); }
bool Registry::mask(ages_asset_id id, MaskView* out) const { return copy_view(find(id), AGES_ASSET_MASK, out); }

bool Registry::add_ref(ages_asset_id id)
{
    const uint32_t i = lower_bound(id);
    if (i >= assets_.size() || assets_[i].id != id) return false;
    ++assets_[i].ref_count;
    return true;
}

void Registry::release(ages_asset_id id)
{
    const uint32_t i = lower_bound(id);
    if (i < assets_.size() && assets_[i].id == id && assets_[i].ref_count) --assets_[i].ref_count;
}

bool Registry::attach(ages_asset_id id, void* attachment, DetachFn detach, void* user)
{
    const uint32_t i = lower_bound(id);
    if (i >= assets_.size() || assets_[i].id != id) return false;
    Asset& a = assets_[i];
    if (a.detach && a.attachment && a.attachment != attachment) a.detach(a.detach_user, a.attachment);
    a.attachment = attachment;
    a.detach = detach;
    a.detach_user = user;
    return true;
}

void* Registry::attachment(ages_asset_id id) const
{
    const Asset* a = find(id);
    return a ? a->attachment : nullptr;
}

}  // namespace anim
}  // namespace ages
