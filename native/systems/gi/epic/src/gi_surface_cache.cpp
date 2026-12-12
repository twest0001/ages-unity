// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: <R>/<P>Scene.cpp (surface cache page and page-bin allocator),
//           <R>/<P>SceneData.h (its declarations),
//           <R>/<P>SceneRendering.cpp (desired card resolution from distance, card
//           capture refresh budget and order),
//           <R>/<P>MeshCards.cpp (resolution level bias from the card aspect)
//           (placeholders: docs/systems/gi/DESIGN.md section 1)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// AGES changes: no page table, so a card above the page size takes one
// contiguous block of pages (the source maps separate pages through its virtual
// page table and borders each page); sizes come out as card rectangles.
#include "epic/src/gi_surface_cache.hpp"

#include <string.h>

namespace ages {
namespace gi {

namespace {

constexpr uint32_t kPage = AGES_GI_PAGE_SIZE;
constexpr uint32_t kMinResLevel = 3;   // 8 texels
constexpr uint32_t kMaxResLevel = 11;  // 2048 texels

uint32_t floor_log2(uint32_t v) { return v ? 31u - uint32_t(__builtin_clz(v)) : 0u; }

bool is_pow2(uint32_t v) { return v && !(v & (v - 1)); }

uint32_t bin_index(uint32_t w, uint32_t h) { return floor_log2(w) + floor_log2(h) * 8u; }

}  // namespace

bool SurfaceCacheAllocator::init(Host host, uint32_t width, uint32_t height)
{
    pages_.init(host, AGES_MEM_STATE);
    for (auto& bin : bins_) bin.init(host, AGES_MEM_STATE);
    pages_x_ = width / kPage;
    pages_y_ = height / kPage;
    free_pages_ = pages_x_ * pages_y_;
    used_texels_ = 0;
    return pages_.resize(pages_x_ * pages_y_);  // zero = free
}

void SurfaceCacheAllocator::clear()
{
    if (pages_.size()) memset(static_cast<void*>(pages_.data()), 0, size_t(pages_.size()) * sizeof(Page));
    for (auto& bin : bins_) bin.clear();
    free_pages_ = pages_x_ * pages_y_;
    used_texels_ = 0;
}

// The first free page, or AGES_GI_INVALID_INDEX.
uint32_t SurfaceCacheAllocator::allocate_page()
{
    if (!free_pages_) return AGES_GI_INVALID_INDEX;
    for (uint32_t i = 0; i < pages_.size(); ++i)
        if (!pages_[i].kind) return i;
    return AGES_GI_INVALID_INDEX;
}

bool SurfaceCacheAllocator::allocate_block(uint32_t bw, uint32_t bh, uint32_t* out_x, uint32_t* out_y)
{
    if (free_pages_ < bw * bh) return false;
    for (uint32_t py = 0; py + bh <= pages_y_; ++py) {
        for (uint32_t px = 0; px + bw <= pages_x_; ++px) {
            bool empty = true;
            for (uint32_t y = 0; empty && y < bh; ++y)
                for (uint32_t x = 0; empty && x < bw; ++x) empty = !pages_[(py + y) * pages_x_ + px + x].kind;
            if (!empty) continue;
            for (uint32_t y = 0; y < bh; ++y)
                for (uint32_t x = 0; x < bw; ++x) pages_[(py + y) * pages_x_ + px + x].kind = 2;
            free_pages_ -= bw * bh;
            *out_x = px * kPage;
            *out_y = py * kPage;
            return true;
        }
    }
    return false;
}

bool SurfaceCacheAllocator::alloc(uint32_t w, uint32_t h, uint32_t* out_x, uint32_t* out_y)
{
    if (!is_pow2(w) || !is_pow2(h)) return false;
    if (w > kPage || h > kPage) {
        if (!allocate_block((w + kPage - 1) / kPage, (h + kPage - 1) / kPage, out_x, out_y)) return false;
        used_texels_ += w * h;
        return true;
    }
    // Sub allocations smaller than the minimum card have no element bits.
    if (w < AGES_GI_MIN_CARD_RES || h < AGES_GI_MIN_CARD_RES) return false;

    Array<uint32_t>& bin = bins_[bin_index(w, h)];
    const uint32_t cols = kPage / w, elements = cols * (kPage / h);

    // The first page of the bin with a free element, else a new one.
    uint32_t page = AGES_GI_INVALID_INDEX;
    for (uint32_t i = 0; i < bin.size(); ++i) {
        if (pages_[bin[i]].free_count) {
            page = bin[i];
            break;
        }
    }
    if (page == AGES_GI_INVALID_INDEX) {
        page = allocate_page();
        if (page == AGES_GI_INVALID_INDEX || !bin.push(page)) return false;
        Page& p = pages_[page];
        memset(&p, 0, sizeof(p));
        p.kind = 1;
        p.bin = bin_index(w, h);
        p.free_count = elements;
        --free_pages_;
    }

    Page& p = pages_[page];
    for (uint32_t e = 0; e < elements; ++e) {
        const uint64_t bit = 1ull << (e & 63);
        if (p.used[e >> 6] & bit) continue;
        p.used[e >> 6] |= bit;
        --p.free_count;
        *out_x = (page % pages_x_) * kPage + (e % cols) * w;
        *out_y = (page / pages_x_) * kPage + (e / cols) * h;
        used_texels_ += w * h;
        return true;
    }
    return false;
}

void SurfaceCacheAllocator::free(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const uint32_t px = x / kPage, py = y / kPage;
    if (!is_pow2(w) || !is_pow2(h) || px >= pages_x_ || py >= pages_y_) return;
    if (w > kPage || h > kPage) {
        const uint32_t bw = (w + kPage - 1) / kPage, bh = (h + kPage - 1) / kPage;
        if (px + bw > pages_x_ || py + bh > pages_y_ || pages_[py * pages_x_ + px].kind != 2) return;
        for (uint32_t j = 0; j < bh; ++j)
            for (uint32_t i = 0; i < bw; ++i) pages_[(py + j) * pages_x_ + px + i].kind = 0;
        free_pages_ += bw * bh;
        used_texels_ -= w * h;
        return;
    }
    const uint32_t page = py * pages_x_ + px;
    Page& p = pages_[page];
    if (p.kind != 1 || p.bin != bin_index(w, h)) return;
    const uint32_t e = ((y % kPage) / h) * (kPage / w) + (x % kPage) / w;
    const uint64_t bit = 1ull << (e & 63);
    if (!(p.used[e >> 6] & bit)) return;
    p.used[e >> 6] &= ~bit;
    ++p.free_count;
    used_texels_ -= w * h;
    if (p.free_count != (kPage / w) * (kPage / h)) return;

    // The page is empty: drop it from its bin and give it back.
    Array<uint32_t>& bin = bins_[p.bin];
    for (uint32_t i = 0; i < bin.size(); ++i) {
        if (bin[i] != page) continue;
        bin[i] = bin.back();
        bin.resize(bin.size() - 1);
        break;
    }
    p.kind = 0;
    ++free_pages_;
}

CaptureRefreshBudget::CaptureRefreshBudget(uint64_t cards_per_frame, uint64_t texels_per_frame, uint64_t cards_used)
{
    // r.<P>Scene.SurfaceCache.CardCaptureRefreshFraction = 0.125: at least one
    // card and one page, and never beyond the frame's card count.
    if (!cards_per_frame || cards_used >= cards_per_frame) return;
    cards_ = cards_per_frame / 8 ? cards_per_frame / 8 : 1;
    if (cards_ > cards_per_frame - cards_used) cards_ = cards_per_frame - cards_used;
    texels_ = texels_per_frame / 8;
    if (texels_ < uint64_t(kPage) * kPage) texels_ = uint64_t(kPage) * kPage;
}

bool CaptureRefreshBudget::take(uint64_t texels)
{
    if (!cards_ || texels > texels_) return false;
    --cards_;
    texels_ -= texels;
    return true;
}

bool card_resolution(float half_u, float half_v, float distance, const CardResolutionParams& params,
                     uint32_t* out_w, uint32_t* out_h, float* out_desired)
{
    // Resolution follows the card's largest extent, capped by a world density.
    const float max_extent = half_u > half_v ? half_u : half_v;
    const float at = distance > params.min_distance ? distance : params.min_distance;
    float desired = params.texel_density_scale * max_extent / at;
    const float cap = params.max_texel_density * max_extent;
    if (cap < desired) desired = cap;
    if (out_desired) *out_desired = desired;
    if (!(desired >= 0.0f)) return false;

    uint32_t texels = desired < float(params.max_resolution) ? uint32_t(desired) : params.max_resolution;
    uint32_t snapped = 1;
    while (snapped < texels) snapped <<= 1;
    if (snapped < params.min_resolution) return false;
    const uint32_t level = floor_log2(snapped > (1u << kMinResLevel) ? snapped : (1u << kMinResLevel));

    // The longer side gets the level; the other is lowered by the aspect.
    uint32_t bias_x = 0, bias_y = 0;
    const float aspect = half_u / (half_v > 1e-20f ? half_v : 1e-20f);
    const float ratio = aspect >= 1.0f ? aspect : 1.0f / (aspect > 1e-20f ? aspect : 1e-20f);
    const uint32_t rounded = ratio < float(1u << 30) ? uint32_t(ratio + 0.5f) : (1u << 30);
    uint32_t bias = floor_log2(rounded);
    if (bias > kMaxResLevel - kMinResLevel) bias = kMaxResLevel - kMinResLevel;
    if (aspect >= 1.0f) bias_y = bias;
    else bias_x = bias;

    auto side = [&](uint32_t b) {
        uint32_t l = level > b + kMinResLevel ? level - b : kMinResLevel;
        if (l > kMaxResLevel) l = kMaxResLevel;
        const uint32_t r = 1u << l;
        return r < params.max_resolution ? r : params.max_resolution;
    };
    *out_w = side(bias_x);
    *out_h = side(bias_y);
    return true;
}

}  // namespace gi
}  // namespace ages
