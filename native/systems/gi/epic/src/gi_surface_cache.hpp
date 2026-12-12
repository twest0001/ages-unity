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
#ifndef AGES_GI_SURFACE_CACHE_HPP
#define AGES_GI_SURFACE_CACHE_HPP

#include "ages/ages_gi.h"
#include "ages/core/core.hpp"

namespace ages {
namespace gi {

// The atlas is divided into pages of AGES_GI_PAGE_SIZE. A page is split into
// equal elements for one element size (a "bin" per power-of-two w x h up to the
// page size); a larger card takes whole pages.
class SurfaceCacheAllocator {
public:
    bool init(Host host, uint32_t width, uint32_t height);
    void clear();
    bool alloc(uint32_t w, uint32_t h, uint32_t* out_x, uint32_t* out_y);
    void free(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
    uint32_t used_texels() const { return used_texels_; }
    uint32_t free_pages() const { return free_pages_; }

private:
    static constexpr uint32_t kNumBins = 64;  // log2 w + 8 * log2 h

    struct Page {
        uint32_t kind;        // 0 free, 1 split into elements, 2 part of a block
        uint32_t bin;         // kind 1
        uint32_t free_count;  // kind 1: free elements
        uint32_t _pad;
        uint64_t used[4];     // kind 1: element bits (at most 16 x 16)
    };

    uint32_t allocate_page();
    bool allocate_block(uint32_t pages_w, uint32_t pages_h, uint32_t* out_x, uint32_t* out_y);

    Array<Page> pages_;
    Array<uint32_t> bins_[kNumBins];  // pages of each element size
    uint32_t pages_x_ = 0, pages_y_ = 0;
    uint32_t free_pages_ = 0;
    uint32_t used_texels_ = 0;
};

struct CardResolutionParams {
    float texel_density_scale;  // texels = scale * half extent / distance (source default 100)
    float max_texel_density;    // texels per host unit of half extent (source: 0.2 per cm)
    float min_distance;         // distances below this count as this (1 cm)
    uint32_t min_resolution;    // smaller requests are not cached
    uint32_t max_resolution;
};

// What one frame may spend re-capturing cards that already have a capture, so
// that material changes show up unasked. `cards_used` is what new captures took
// of `cards_per_frame`. The caller offers cards oldest capture first and stops at
// the first one take() refuses.
class CaptureRefreshBudget {
public:
    CaptureRefreshBudget(uint64_t cards_per_frame, uint64_t texels_per_frame, uint64_t cards_used);
    bool take(uint64_t texels);

private:
    uint64_t cards_ = 0;
    uint64_t texels_ = 0;
};

// Atlas size of a card with face half extents u, v at `distance` from the viewer.
// False when the card is too small there to be cached. `out_desired` (optional)
// gets the unrounded request.
bool card_resolution(float half_u, float half_v, float distance, const CardResolutionParams& params,
                     uint32_t* out_w, uint32_t* out_h, float* out_desired);

}  // namespace gi
}  // namespace ages

#endif
