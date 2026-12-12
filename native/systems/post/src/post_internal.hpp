// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Internal data of the post plugin: plain data, written field by field to state.
#ifndef AGES_POST_INTERNAL_HPP
#define AGES_POST_INTERNAL_HPP

#include <string.h>

#include "ages/core/core.hpp"
#include "post/post_core.h"

namespace ages {
namespace post {

struct View {
    ages_post_view_desc desc;
    post_core_view core;
    // Not saved: AGES_POST_DIRTY_BOKEH_LUT / BLOOM_KERNEL still to report after a
    // state load, each on the first frame that runs its pass.
    uint32_t reprepare = 0;
};

}  // namespace post
}  // namespace ages

struct ages_plugin_ctx {
    ::ages::Host host;
    ::ages::HandlePool views;
    ::ages::Array<::ages::post::View> view_data; // indexed by HandlePool::index
    ages_post_quality quality;

    explicit ages_plugin_ctx(::ages::Host h) : host(h)
    {
        views.init(h, AGES_POST_MAX_VIEWS);
        view_data.init(h);
        post_core_quality_preset(AGES_POST_PRESET_DESKTOP, &quality);
    }
    void clear_state()
    {
        views.clear();
        view_data.clear();
        post_core_quality_preset(AGES_POST_PRESET_DESKTOP, &quality);
    }
    ::ages::post::View* view(ages_post_view h)
    {
        return views.valid(h.id) ? &view_data[::ages::HandlePool::index(h.id)] : nullptr;
    }
};

namespace ages {
namespace post {

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace post
}  // namespace ages

#endif
