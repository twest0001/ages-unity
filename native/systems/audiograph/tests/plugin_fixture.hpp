// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin loaded into a counting test host, with one-line helpers.
#ifndef AGES_AG_TESTS_PLUGIN_FIXTURE_HPP
#define AGES_AG_TESTS_PLUGIN_FIXTURE_HPP

#include <vector>

#include "ages/ages_audiograph.h"
#include "tests/blob_builder.hpp"
#include "tests/op_harness.hpp"

AGES_EXTERN_C const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace ages {
namespace ag {
namespace test {

struct Plugin {
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_ag_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Plugin()
    {
        CHECK(desc && desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_ag_api*>(desc->api);
    }
    ~Plugin()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    Plugin(const Plugin&) = delete;

    ages_result register_graph(uint64_t id, const std::vector<uint8_t>& blob, uint32_t flags = 0)
    {
        ages_cview view = {};
        view.data = blob.data();
        view.count = (uint32_t)blob.size();
        view.stride = 1;
        return api->graph_register(ctx, id, view, flags);
    }
    ages_ag_instance create(uint64_t graph, uint32_t block_frames, uint32_t flags, uint32_t sample_rate = 48000,
                            uint64_t seed = 1)
    {
        ages_ag_instance_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AG_INSTANCE_DESC_VERSION;
        d.graph_id = graph;
        d.sample_rate = sample_rate;
        d.block_frames = block_frames;
        d.flags = flags;
        d.seed = seed;
        ages_ag_instance i = {};
        CHECK(api->instance_create(ctx, &d, &i) == AGES_OK);
        return i;
    }
    ages_ag_render_item render(ages_ag_instance i, float* out, uint32_t frames, uint32_t channels,
                               ages_ag_event* events = nullptr, uint32_t event_capacity = 0, uint32_t flags = 0)
    {
        ages_ag_render_item item = {};
        item.instance = i;
        item.out = out;
        item.out_channels = channels;
        item.flags = flags;
        ages_ag_render_packet packet = {};
        packet.size = sizeof packet;
        packet.version = AGES_AG_RENDER_PACKET_VERSION;
        packet.items = &item;
        packet.events = events;
        packet.item_count = 1;
        packet.frames = frames;
        packet.events_per_item = event_capacity;
        api->render_range(ctx, &packet, 0, 1);
        return item;
    }
};

} // namespace test
} // namespace ag
} // namespace ages

#endif
