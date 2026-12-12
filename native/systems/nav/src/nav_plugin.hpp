// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin context, and the table entries that need the navmesh library.
#ifndef AGES_NAV_PLUGIN_HPP
#define AGES_NAV_PLUGIN_HPP

#include "nav_world.hpp"

namespace ages {
namespace nav {

struct Asset {
    uint64_t id;
    uint8_t* blob;
    uint64_t size;
    uint32_t users;  // worlds' tiles taken from it (the navmesh code counts)
    uint32_t _pad;
};

}  // namespace nav
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::nav::SpaceMap space;
    ages::HandlePool worlds;
    ages::Array<ages::nav::World*> world_data;  // by slot index
    ages::Array<ages::nav::Asset> assets;
    ages::HandlePool builds;                    // build handles
    ages::Array<void*> build_data;              // by slot index: nav_build.cpp's Build*

    explicit ages_plugin_ctx(ages::Host h)
        : host(h), space(ages::nav::SpaceMap::from(h.space())), worlds(h, AGES_NAV_MAX_WORLDS), builds(h, 64)
    {
        build_data.init(h);
        world_data.init(h);
        assets.init(h);
    }
    ~ages_plugin_ctx() { clear_state(); clear_assets(); }

    ages::nav::World* world(ages_nav_world w)
    {
        return worlds.valid(w.id) ? world_data[ages::HandlePool::index(w.id)] : nullptr;
    }
    void clear_state()  // worlds only: assets are the host's and stay
    {
        for (uint32_t i = 0; i < world_data.size(); ++i) {
            host.destroy(world_data[i]);
            world_data[i] = nullptr;
        }
        world_data.clear();
        worlds.clear();
        for (uint32_t i = 0; i < assets.size(); ++i) assets[i].users = 0;
    }
    void clear_assets()
    {
        for (uint32_t i = 0; i < assets.size(); ++i) host.free(assets[i].blob);
        assets.clear();
    }
};

namespace ages {
namespace nav {

// ---- need Detour (stubs in nav_navmesh_stubs.cpp until written) -----------------
ages_result AGES_CALL world_add_asset_tiles(ages_plugin_ctx*, ages_nav_world, uint64_t, ages_cview);
ages_result AGES_CALL world_remove_tiles(ages_plugin_ctx*, ages_nav_world, ages_cview);
ages_result AGES_CALL world_cook(ages_plugin_ctx*, ages_nav_world, const ages_writer*);
ages_result AGES_CALL tiles_in_bounds(ages_plugin_ctx*, ages_nav_world, const ages_vec3*, const ages_vec3*, ages_view,
                                      uint32_t*);
ages_result AGES_CALL tiles_read(ages_plugin_ctx*, ages_nav_world, uint32_t, ages_view, uint32_t*);
ages_result AGES_CALL build_begin(ages_plugin_ctx*, const ages_nav_build_desc*, ages_nav_build*, uint32_t*);
ages_result AGES_CALL build_range(ages_plugin_ctx*, ages_nav_build, uint32_t, uint32_t, uint32_t);
ages_result AGES_CALL build_end(ages_plugin_ctx*, ages_nav_build, ages_nav_build_result*);
ages_result AGES_CALL build_cancel(ages_plugin_ctx*, ages_nav_build);
ages_result AGES_CALL query_paths(ages_plugin_ctx*, ages_nav_world, const ages_nav_path_batch*, uint32_t, uint32_t,
                                  uint32_t);
ages_result AGES_CALL query_points(ages_plugin_ctx*, ages_nav_world, const ages_nav_batch*, uint32_t, uint32_t,
                                   uint32_t);
ages_result AGES_CALL query_rays(ages_plugin_ctx*, ages_nav_world, const ages_nav_batch*, uint32_t, uint32_t,
                                 uint32_t);
ages_result AGES_CALL debug_snapshot(ages_plugin_ctx*, ages_nav_world, const ages_writer*);
ages_result AGES_CALL tile_read_mesh(ages_plugin_ctx*, ages_nav_world, const ages_nav_tile_coord*, ages_view,
                                     ages_view, uint32_t*, uint32_t*);

}  // namespace nav
}  // namespace ages

#endif
