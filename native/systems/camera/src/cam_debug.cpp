// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// READ calls: poses, control rotation, the blend stacks and framing zones.
#include "src/cam_internal.hpp"

namespace ages {
namespace camera {

ages_result AGES_CALL poses_read(ages_plugin_ctx* ctx, const ages_camera_view* views, ages_camera_pose* out, uint32_t count)
{
    if (!ctx || (count && (!views || !out))) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ViewRec* v = find_view(ctx, views[i]);
        if (!v) return AGES_ERR_INVALID_HANDLE;
        out[i] = v->pose;
    }
    return AGES_OK;
}

ages_result AGES_CALL control_rotation_read(ages_plugin_ctx* ctx, ages_camera_view view, ages_vec3* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    *out = v->control_rotation;
    return AGES_OK;
}

ages_result AGES_CALL debug_stack(ages_plugin_ctx* ctx, ages_camera_view view, ages_camera_debug_entry* out, uint32_t capacity,
                                  uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    uint32_t n = 0;
    for (uint32_t layer = 0; layer < kLayers; ++layer) {
        const ages_camera_epic_stack* s = v->stacks[layer];
        for (uint32_t i = 0; s && i < s->count; ++i, ++n) {
            if (n >= capacity) continue;
            const ages_camera_epic_entry& e = s->entries[i];
            ages_camera_debug_entry d = {};
            d.entry = e.id;
            d.rig = e.rig;
            d.layer = int32_t(layer);
            d.blend_factor = e.blend_factor;
            d.age = e.age;
            d.push_factor = e.push_factor;
            if (e.flags & AGES_CAMERA_EPIC_ENTRY_FROZEN) d.flags |= AGES_CAMERA_ENTRY_FROZEN;
            if (layer != AGES_CAMERA_LAYER_MAIN || i + 1 == s->count) d.flags |= AGES_CAMERA_ENTRY_ACTIVE;
            out[n] = d;
        }
    }
    *out_count = n;
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL debug_framing(ages_plugin_ctx* ctx, ages_camera_view view, ages_camera_debug_framing* out,
                                    uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const ViewRec* v = find_view(ctx, view);
    if (!v) return AGES_ERR_INVALID_HANDLE;
    uint32_t n = 0;
    for (uint32_t layer = 0; layer < kLayers; ++layer) {
        const ages_camera_epic_stack* s = v->stacks[layer];
        for (uint32_t i = 0; s && i < s->count; ++i) {
            const ages_camera_epic_entry& e = s->entries[i];
            const SetRec* set = find_set(ctx, e.asset_id);
            const ages_camera_rig* rig = set ? ages_camera_epic_find_rig(&set->view, e.rig) : nullptr;
            for (uint32_t k = 0; rig && k < rig->node_count; ++k) {
                const ages_camera_node& node = set->view.nodes[rig->first_node + k];
                if (node.type != AGES_CAMERA_NODE_FRAMING_DOLLY && node.type != AGES_CAMERA_NODE_FRAMING_PANNING) continue;
                if (n < capacity) {
                    ages_camera_debug_framing d = {};
                    ages_camera_epic_framing_debug(&node, &e.nodes[k], &d);
                    d.entry = e.id;
                    out[n] = d;
                }
                ++n;
            }
        }
    }
    *out_count = n;
    return n > capacity ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

} // namespace camera
} // namespace ages
