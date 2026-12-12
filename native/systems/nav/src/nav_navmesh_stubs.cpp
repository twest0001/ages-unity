// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Asset tiles, cooking and the debug snapshot: not written yet (nav_navmesh.cpp has the rest).
#include "nav_plugin.hpp"

namespace ages {
namespace nav {

ages_result AGES_CALL world_add_asset_tiles(ages_plugin_ctx*, ages_nav_world, uint64_t, ages_cview)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result AGES_CALL world_remove_tiles(ages_plugin_ctx*, ages_nav_world, ages_cview) { return AGES_ERR_UNSUPPORTED; }
ages_result AGES_CALL world_cook(ages_plugin_ctx*, ages_nav_world, const ages_writer*) { return AGES_ERR_UNSUPPORTED; }
ages_result AGES_CALL debug_snapshot(ages_plugin_ctx*, ages_nav_world, const ages_writer*)
{
    return AGES_ERR_UNSUPPORTED;
}

}  // namespace nav
}  // namespace ages
