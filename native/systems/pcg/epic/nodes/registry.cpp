// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/PCGSettings.cpp, Private/Helpers/PCGSettingsHelpers.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The node kinds of this build, parameter overrides and the priority policy.
#include <stddef.h>

#include "epic/nodes/common.hpp"
#include "epic/sched/priority.hpp"

namespace ages {
namespace pcg {
namespace {

enum Field : uint8_t { F32, F64, I32, U32, FLAG, ENUM, DVEC3, SELECTOR, NAME, STRING };

struct Override {
    int32_t kind;
    uint16_t offset;
    Field type;
    uint8_t max;  // ENUM
};

#define OV(KIND, TYPE, FIELD, T) {AGES_PCG_NODE_##KIND, uint16_t(offsetof(TYPE, FIELD)), T, 0}
#define OE(KIND, TYPE, FIELD, MAX) {AGES_PCG_NODE_##KIND, uint16_t(offsetof(TYPE, FIELD)), ENUM, MAX}

using SetParam = ages_pcg_get_param_settings;
using SetPoints = ages_pcg_create_points_settings;
using SetGrid = ages_pcg_create_points_grid_settings;
using SetSurface = ages_pcg_surface_sampler_settings;
using SetXform = ages_pcg_transform_points_settings;
using SetDensity = ages_pcg_density_filter_settings;
using SetPrune = ages_pcg_self_pruning_settings;
using SetNoise = ages_pcg_spatial_noise_settings;
using SetSpawner = ages_pcg_spawner_settings;
using SetDebug = ages_pcg_debug_settings;
using SetRemap = ages_pcg_density_remap_settings;
using SetBounds = ages_pcg_bounds_modifier_settings;
using SetExtents = ages_pcg_extents_modifier_settings;
using SetNormal = ages_pcg_normal_to_density_settings;
using SetSelect = ages_pcg_select_points_settings;
using SetSeed = ages_pcg_generate_seed_settings;
using SetANoise = ages_pcg_attribute_noise_settings;
using SetCopy = ages_pcg_copy_points_settings;
using SetDistance = ages_pcg_distance_settings;
using SetDiff = ages_pcg_difference_settings;
using SetSpline = ages_pcg_spline_sampler_settings;
using SetRay = ages_pcg_world_raycast_settings;
using SetUnion = ages_pcg_union_settings;
using SetInter = ages_pcg_intersection_settings;
using SetProject = ages_pcg_projection_settings;
using SetVolume = ages_pcg_volume_sampler_settings;
using SetMesh = ages_pcg_mesh_sampler_settings;
using SetHit = ages_pcg_world_ray_hit_settings;
using SetFilter = ages_pcg_attribute_filter_settings;
using SetRange = ages_pcg_attribute_filter_range_settings;
using SetCreateAttr = ages_pcg_create_attribute_settings;
using SetTags = ages_pcg_add_tags_settings;
using SetByTag = ages_pcg_filter_by_tag_settings;
using SetBranch = ages_pcg_branch_settings;
using SetSwitch = ages_pcg_switch_settings;
using SetMaths = ages_pcg_metadata_maths_settings;

constexpr Override kOverrides[] = {
    OV(GET_PARAM, SetParam, param_name, NAME),
    OE(CREATE_POINTS, SetPoints, coordinate_space, AGES_PCG_SPACE_CELL),
    OV(CREATE_POINTS, SetPoints, cull_outside_volume, FLAG),
    OV(CREATE_POINTS_GRID, SetGrid, grid_extents, DVEC3),
    OV(CREATE_POINTS_GRID, SetGrid, cell_size, DVEC3),
    OV(CREATE_POINTS_GRID, SetGrid, point_steepness, F32),
    OE(CREATE_POINTS_GRID, SetGrid, coordinate_space, AGES_PCG_SPACE_CELL),
    OV(CREATE_POINTS_GRID, SetGrid, set_points_bounds, FLAG),
    OV(CREATE_POINTS_GRID, SetGrid, cull_outside_volume, FLAG),
    OE(CREATE_POINTS_GRID, SetGrid, point_position, AGES_PCG_POINTPOS_CELL_CORNERS),
    OV(SURFACE_SAMPLER, SetSurface, point_extents, DVEC3),
    OV(SURFACE_SAMPLER, SetSurface, points_per_square_meter, F32),
    OV(SURFACE_SAMPLER, SetSurface, looseness, F32),
    OV(SURFACE_SAMPLER, SetSurface, unbounded, FLAG),
    OV(SURFACE_SAMPLER, SetSurface, apply_density_to_points, FLAG),
    OV(SURFACE_SAMPLER, SetSurface, point_steepness, F32),
    OV(SURFACE_SAMPLER, SetSurface, keep_zero_density_points, FLAG),
    OV(SURFACE_SAMPLER, SetSurface, use_legacy_grid, FLAG),
    OV(TRANSFORM_POINTS, SetXform, offset_min, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, offset_max, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, rotation_min, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, rotation_max, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, scale_min, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, scale_max, DVEC3),
    OV(TRANSFORM_POINTS, SetXform, apply_to_attribute, FLAG),
    OV(TRANSFORM_POINTS, SetXform, attribute_name, NAME),
    OV(TRANSFORM_POINTS, SetXform, absolute_offset, FLAG),
    OV(TRANSFORM_POINTS, SetXform, absolute_rotation, FLAG),
    OV(TRANSFORM_POINTS, SetXform, absolute_scale, FLAG),
    OV(TRANSFORM_POINTS, SetXform, uniform_scale, FLAG),
    OV(TRANSFORM_POINTS, SetXform, recompute_seed, FLAG),
    OV(DENSITY_FILTER, SetDensity, lower_bound, F32),
    OV(DENSITY_FILTER, SetDensity, upper_bound, F32),
    OV(DENSITY_FILTER, SetDensity, invert_filter, FLAG),
    OV(DENSITY_FILTER, SetDensity, normalize_output_density, FLAG),
    OV(DENSITY_FILTER, SetDensity, keep_zero_density_points, FLAG),
    OE(SELF_PRUNING, SetPrune, pruning_type, AGES_PCG_PRUNE_REMOVE_DUPLICATES),
    OV(SELF_PRUNING, SetPrune, comparison_sel, SELECTOR),
    OV(SELF_PRUNING, SetPrune, radius_similarity_factor, F32),
    OV(SELF_PRUNING, SetPrune, randomized_pruning, FLAG),
    OV(SPATIAL_NOISE, SetNoise, random_offset, DVEC3),
    OV(SPATIAL_NOISE, SetNoise, voronoi_cell_randomness, F64),
    OE(SPATIAL_NOISE, SetNoise, mode, AGES_PCG_NOISE_EDGE_MASK_2D),
    OE(SPATIAL_NOISE, SetNoise, edge_mask_mode, AGES_PCG_NOISEMASK_FBM),
    OV(SPATIAL_NOISE, SetNoise, iterations, I32),
    OV(SPATIAL_NOISE, SetNoise, tiling, FLAG),
    OV(SPATIAL_NOISE, SetNoise, brightness, F32),
    OV(SPATIAL_NOISE, SetNoise, contrast, F32),
    OV(SPATIAL_NOISE, SetNoise, value_target_sel, SELECTOR),
    OV(SPATIAL_NOISE, SetNoise, voronoi_cell_id_sel, SELECTOR),
    OV(SPATIAL_NOISE, SetNoise, voronoi_orient_samples_to_cell_edge, FLAG),
    OV(SPATIAL_NOISE, SetNoise, tiled_voronoi_resolution, I32),
    OV(SPATIAL_NOISE, SetNoise, tiled_voronoi_edge_blend_cell_count, I32),
    OV(SPATIAL_NOISE, SetNoise, edge_blend_distance, F32),
    OV(SPATIAL_NOISE, SetNoise, edge_blend_curve_offset, F32),
    OV(SPATIAL_NOISE, SetNoise, edge_blend_curve_intensity, F32),
    OV(MESH_SPAWNER, SetSpawner, attribute_sel, SELECTOR),
    OV(MESH_SPAWNER, SetSpawner, out_attribute_name, NAME),
    OV(MESH_SPAWNER, SetSpawner, apply_bounds_to_points, FLAG),
    OV(DEBUG, SetDebug, color_sel, SELECTOR),
    OV(DEBUG, SetDebug, point_scale, F32),
    OV(DENSITY_REMAP, SetRemap, in_range_min, F32),
    OV(DENSITY_REMAP, SetRemap, in_range_max, F32),
    OV(DENSITY_REMAP, SetRemap, out_range_min, F32),
    OV(DENSITY_REMAP, SetRemap, out_range_max, F32),
    OV(DENSITY_REMAP, SetRemap, exclude_values_outside_input_range, FLAG),
    OV(BOUNDS_MODIFIER, SetBounds, bounds_min, DVEC3),
    OV(BOUNDS_MODIFIER, SetBounds, bounds_max, DVEC3),
    OE(BOUNDS_MODIFIER, SetBounds, mode, AGES_PCG_BOUNDSMOD_SCALE),
    OV(BOUNDS_MODIFIER, SetBounds, affect_steepness, FLAG),
    OV(BOUNDS_MODIFIER, SetBounds, steepness, F32),
    OV(EXTENTS_MODIFIER, SetExtents, extents, DVEC3),
    OE(EXTENTS_MODIFIER, SetExtents, mode, AGES_PCG_EXTMOD_MULTIPLY),
    OV(NORMAL_TO_DENSITY, SetNormal, normal, DVEC3),
    OV(NORMAL_TO_DENSITY, SetNormal, offset, F64),
    OV(NORMAL_TO_DENSITY, SetNormal, strength, F64),
    OE(NORMAL_TO_DENSITY, SetNormal, density_mode, AGES_PCG_N2D_DIVIDE),
    OV(SELECT_POINTS, SetSelect, ratio, F32),
    OV(SELECT_POINTS, SetSelect, keep_zero_density_points, FLAG),
    OE(GENERATE_SEED, SetSeed, source, AGES_PCG_SEEDSRC_HASH_STRING),
    OV(GENERATE_SEED, SetSeed, source_string, STRING),
    OV(GENERATE_SEED, SetSeed, seed_source_sel, SELECTOR),
    OV(GENERATE_SEED, SetSeed, reset_seed_per_input, FLAG),
    OV(GENERATE_SEED, SetSeed, output_sel, SELECTOR),
    OV(ATTRIBUTE_NOISE, SetANoise, input_sel, SELECTOR),
    OV(ATTRIBUTE_NOISE, SetANoise, output_sel, SELECTOR),
    OE(ATTRIBUTE_NOISE, SetANoise, mode, AGES_PCG_ANOISE_MULTIPLY),
    OV(ATTRIBUTE_NOISE, SetANoise, noise_min, F32),
    OV(ATTRIBUTE_NOISE, SetANoise, noise_max, F32),
    OV(ATTRIBUTE_NOISE, SetANoise, invert_source, FLAG),
    OV(ATTRIBUTE_NOISE, SetANoise, clamp_result, FLAG),
    OV(ATTRIBUTE_NOISE, SetANoise, has_custom_seed_source, FLAG),
    OV(ATTRIBUTE_NOISE, SetANoise, custom_seed_sel, SELECTOR),
    OE(COPY_POINTS, SetCopy, rotation_inheritance, AGES_PCG_INHERIT_TARGET),
    OV(COPY_POINTS, SetCopy, apply_target_rotation_to_positions, FLAG),
    OE(COPY_POINTS, SetCopy, scale_inheritance, AGES_PCG_INHERIT_TARGET),
    OV(COPY_POINTS, SetCopy, apply_target_scale_to_positions, FLAG),
    OE(COPY_POINTS, SetCopy, color_inheritance, AGES_PCG_INHERIT_TARGET),
    OE(COPY_POINTS, SetCopy, seed_inheritance, AGES_PCG_INHERIT_TARGET),
    OE(COPY_POINTS, SetCopy, attribute_inheritance, AGES_PCG_ATTRINHERIT_NONE),
    OE(COPY_POINTS, SetCopy, tag_inheritance, AGES_PCG_TAGINHERIT_TARGET),
    OV(COPY_POINTS, SetCopy, copy_each_source_on_every_target, FLAG),
    OV(DISTANCE, SetDistance, maximum_distance, F64),
    OV(DISTANCE, SetDistance, output_to_attribute, FLAG),
    OV(DISTANCE, SetDistance, output_sel, SELECTOR),
    OV(DISTANCE, SetDistance, output_distance_vector, FLAG),
    OV(DISTANCE, SetDistance, set_density, FLAG),
    OE(DISTANCE, SetDistance, source_shape, AGES_PCG_DISTSHAPE_CENTER),
    OE(DISTANCE, SetDistance, target_shape, AGES_PCG_DISTSHAPE_CENTER),
    OV(DISTANCE, SetDistance, check_source_against_respective_target, FLAG),
    OE(DIFFERENCE, SetDiff, density_function, AGES_PCG_DIFFDENS_BINARY),
    OE(DIFFERENCE, SetDiff, mode, AGES_PCG_DIFFMODE_DISCRETE),
    OV(DIFFERENCE, SetDiff, diff_attributes, FLAG),
    OV(DIFFERENCE, SetDiff, keep_zero_density_points, FLAG),
    OV(VOLUME_SAMPLER, SetVolume, voxel_size, DVEC3),
    OV(VOLUME_SAMPLER, SetVolume, unbounded, FLAG),
    OV(VOLUME_SAMPLER, SetVolume, point_steepness, F32),
    OE(MESH_SAMPLER, SetMesh, method, AGES_PCG_MESHSAMPLE_ONE_PER_VERTEX),
    OV(MESH_SAMPLER, SetMesh, flags, U32),
    OV(MESH_SAMPLER, SetMesh, color_channel, U32),
    OV(MESH_SAMPLER, SetMesh, uv_channel, I32),
    OV(MESH_SAMPLER, SetMesh, point_steepness, F32),
    OV(MESH_SAMPLER, SetMesh, uv_name, NAME),
    OV(MESH_SAMPLER, SetMesh, triangle_id_name, NAME),
    OV(WORLD_RAY_HIT, SetHit, ray_direction, DVEC3),
    OV(WORLD_RAY_HIT, SetHit, ray_length, F64),
    OV(WORLD_RAY_HIT, SetHit, layer_mask, U32),
    OV(WORLD_RAY_HIT, SetHit, query_flags, U32),
    OV(WORLD_RAY_HIT, SetHit, hit_object_name, NAME),
    OE(ATTRIBUTE_FILTER, SetFilter, op, AGES_PCG_FILTEROP_MATCHES),
    OV(ATTRIBUTE_FILTER, SetFilter, target_sel, SELECTOR),
    OV(ATTRIBUTE_FILTER, SetFilter, generate_output_even_if_empty, FLAG),
    OV(ATTRIBUTE_FILTER_RANGE, SetRange, target_sel, SELECTOR),
    OV(ATTRIBUTE_FILTER_RANGE, SetRange, generate_output_even_if_empty, FLAG),
    OV(CREATE_ATTRIBUTE, SetCreateAttr, output_name, NAME),
    OV(ADD_TAGS, SetTags, tags, STRING),
    OV(ADD_TAGS, SetTags, prefix, STRING),
    OV(ADD_TAGS, SetTags, suffix, STRING),
    OE(FILTER_BY_TAG, SetByTag, operation, AGES_PCG_TAGFILTER_REMOVE_TAGGED),
    OE(FILTER_BY_TAG, SetByTag, match, AGES_PCG_STRMATCH_MATCHES),
    OV(FILTER_BY_TAG, SetByTag, tags, STRING),
    OV(BRANCH, SetBranch, output_to_b, FLAG),
    OE(SWITCH, SetSwitch, selection_mode, AGES_PCG_SWITCH_STRING),
    OV(SWITCH, SetSwitch, integer_selection, I32),
    OV(SWITCH, SetSwitch, string_selection, STRING),
    OV(METADATA_MATHS, SetMaths, operation, U32),
    OV(METADATA_MATHS, SetMaths, force_rounding_to_int, FLAG),
    OV(METADATA_MATHS, SetMaths, force_to_double, FLAG),
    OV(METADATA_MATHS, SetMaths, input1_sel, SELECTOR),
    OV(METADATA_MATHS, SetMaths, input2_sel, SELECTOR),
    OV(METADATA_MATHS, SetMaths, input3_sel, SELECTOR),
    OV(METADATA_MATHS, SetMaths, output_sel, SELECTOR),
    OE(UNION, SetUnion, type, AGES_PCG_UNION_KEEP_ALL),
    OE(UNION, SetUnion, density_function, AGES_PCG_UNIONDENS_BINARY),
    OE(INTERSECTION, SetInter, density_function, AGES_PCG_INTERDENS_MINIMUM),
    OV(INTERSECTION, SetInter, keep_zero_density_points, FLAG),
    OV(PROJECTION, SetProject, project_positions, FLAG),
    OV(PROJECTION, SetProject, project_rotations, FLAG),
    OV(PROJECTION, SetProject, project_scales, FLAG),
    OE(PROJECTION, SetProject, color_blend, AGES_PCG_COLORBLEND_MULTIPLY),
    OV(PROJECTION, SetProject, attribute_list, STRING),
    OE(PROJECTION, SetProject, attribute_mode, AGES_PCG_ATTRLIST_INCLUDE),
    OE(PROJECTION, SetProject, attribute_merge, AGES_PCG_MDOP_TARGET_VALUE),
    OE(PROJECTION, SetProject, tag_merge, AGES_PCG_TAGMERGE_BOTH),
    OV(PROJECTION, SetProject, force_collapse_to_point, FLAG),
    OV(PROJECTION, SetProject, keep_zero_density_points, FLAG),
    OV(WORLD_RAYCAST, SetRay, ray_direction, DVEC3),
    OV(WORLD_RAYCAST, SetRay, ray_length, F64),
    OE(WORLD_RAYCAST, SetRay, raycast_mode, AGES_PCG_RAYMODE_SEGMENTS),
    OV(WORLD_RAYCAST, SetRay, override_ray_directions, FLAG),
    OV(WORLD_RAYCAST, SetRay, override_ray_lengths, FLAG),
    OV(WORLD_RAYCAST, SetRay, keep_original_point_on_miss, FLAG),
    OV(WORLD_RAYCAST, SetRay, unbounded, FLAG),
    OV(WORLD_RAYCAST, SetRay, layer_mask, U32),
    OV(WORLD_RAYCAST, SetRay, apply_hit_normal, FLAG),
    OV(WORLD_RAYCAST, SetRay, origin_sel, SELECTOR),
    OV(WORLD_RAYCAST, SetRay, ray_direction_sel, SELECTOR),
    OV(WORLD_RAYCAST, SetRay, end_point_sel, SELECTOR),
    OV(WORLD_RAYCAST, SetRay, ray_length_sel, SELECTOR),
    OV(WORLD_RAYCAST, SetRay, hit_object_name, NAME),
    OE(SPLINE_SAMPLER, SetSpline, dimension, AGES_PCG_SPLINE_DIM_ON_INTERIOR),
    OE(SPLINE_SAMPLER, SetSpline, mode, AGES_PCG_SPLINE_MODE_NUM_SAMPLES),
    OE(SPLINE_SAMPLER, SetSpline, fill, AGES_PCG_SPLINE_FILL_EDGES_ONLY),
    OV(SPLINE_SAMPLER, SetSpline, subdivisions_per_segment, I32),
    OV(SPLINE_SAMPLER, SetSpline, distance_increment, F32),
    OV(SPLINE_SAMPLER, SetSpline, num_samples, I32),
    OV(SPLINE_SAMPLER, SetSpline, num_planar_subdivisions, I32),
    OV(SPLINE_SAMPLER, SetSpline, num_height_subdivisions, I32),
    OV(SPLINE_SAMPLER, SetSpline, start_offset, F32),
    OV(SPLINE_SAMPLER, SetSpline, end_offset, F32),
    OV(SPLINE_SAMPLER, SetSpline, max_random_offset_normalized, F32),
    OV(SPLINE_SAMPLER, SetSpline, fit_to_curve, FLAG),
    OV(SPLINE_SAMPLER, SetSpline, interior_sample_spacing, F32),
    OV(SPLINE_SAMPLER, SetSpline, interior_border_sample_spacing, F32),
    OV(SPLINE_SAMPLER, SetSpline, treat_spline_as_polyline, FLAG),
    OE(SPLINE_SAMPLER, SetSpline, interior_orientation, AGES_PCG_SPLINE_ORIENT_FOLLOW_CURVATURE),
    OV(SPLINE_SAMPLER, SetSpline, project_onto_surface, FLAG),
    OV(SPLINE_SAMPLER, SetSpline, unbounded, FLAG),
    OV(SPLINE_SAMPLER, SetSpline, point_steepness, F32),
    OE(SPLINE_SAMPLER, SetSpline, seeding_mode, AGES_PCG_SPLINE_SEED_FROM_INDEX),
    OV(SPLINE_SAMPLER, SetSpline, seed_from_local_position, FLAG),
    OV(SPLINE_SAMPLER, SetSpline, seed_from_2d_position, FLAG),
};

#undef OV
#undef OE

// The first value of the parameter data: an element attribute, else a data one.
bool first_value(const Data* param, Value* out, Frame* frame)
{
    if (!param || !param->vt) return false;
    const PcgData* d = as_pcg(param);
    *frame = d->frame;
    const AttrTable* tables[] = {&d->elements, &d->domain};
    for (const AttrTable* t : tables) {
        if (!t->column_count() || (t == &d->elements && !t->rows())) continue;
        int32_t col = 0;
        if (d->last.base == SEL_ATTRIBUTE && t->find(d->last.name_id) >= 0) col = t->find(d->last.name_id);
        *out = t->get(col, 0);
        return true;
    }
    return false;
}

bool apply_override(int32_t kind, void* settings, uint32_t offset, const Data* param, Strings& strings, DiagSink& diag)
{
    // Prefab spawners share the mesh spawner's settings.
    const int32_t table_kind = kind == AGES_PCG_NODE_PREFAB_SPAWNER ? AGES_PCG_NODE_MESH_SPAWNER : kind;
    const Override* o = nullptr;
    for (const Override& c : kOverrides)
        if (c.kind == table_kind && c.offset == offset) {
            o = &c;
            break;
        }
    Value value;
    Frame frame = {};
    bool ok = o && first_value(param, &value, &frame);
    uint8_t* field = static_cast<uint8_t*>(settings) + offset;
    Value converted;
    if (ok) {
        switch (o->type) {
        case F32:
            ok = attr_type_numeric(value.type);
            if (ok) {
                const float v = static_cast<float>(value_number(value));
                ok = __builtin_isfinite(v);
                if (ok) memcpy(field, &v, sizeof v);
            }
            break;
        case F64:
            ok = attr_type_numeric(value.type) && dfinite(value_number(value));
            if (ok) {
                const double v = value_number(value);
                memcpy(field, &v, sizeof v);
            }
            break;
        case I32:
        case U32:
        case FLAG:
        case ENUM: {
            ok = attr_type_numeric(value.type);
            if (!ok) break;
            int32_t v = to_i32(value_number(value));
            if (o->type == FLAG) v = value_number(value) != 0.0 ? 1 : 0;
            if (o->type == ENUM) ok = v >= 0 && v <= o->max;
            if (o->type == U32) ok = v >= 0;
            if (ok) memcpy(field, &v, sizeof v);
            break;
        }
        case DVEC3:
            ok = value_convert(value, AGES_PCG_ATTR_VEC3, frame, &converted) && dfinite(converted.d[0]) &&
                 dfinite(converted.d[1]) && dfinite(converted.d[2]);
            if (ok) memcpy(field, converted.d, 3 * sizeof(double));
            break;
        case SELECTOR: {
            ok = value.type == AGES_PCG_ATTR_STRING || value.type == AGES_PCG_ATTR_NAME;
            if (!ok) break;
            const uint32_t at = strings.add_local(strings.text(static_cast<uint32_t>(value.u)));
            Selector s;
            ok = at != AGES_PCG_NONE && nodes::read_selector(strings, at, selector_none(), &s);
            if (ok) memcpy(field, &at, sizeof at);
            break;
        }
        case STRING: {
            ok = value.type == AGES_PCG_ATTR_STRING || value.type == AGES_PCG_ATTR_NAME;
            if (!ok) break;
            const uint32_t at = strings.add_local(strings.text(static_cast<uint32_t>(value.u)));
            ok = at != AGES_PCG_NONE;
            if (ok) memcpy(field, &at, sizeof at);
            break;
        }
        case NAME: {
            ok = value.type == AGES_PCG_ATTR_STRING || value.type == AGES_PCG_ATTR_NAME;
            if (ok) {
                const uint32_t v = static_cast<uint32_t>(value.u);
                memcpy(field, &v, sizeof v);
            }
            break;
        }
        }
    }
    if (!ok)
        diag.report(AGES_LOG_WARN, AGES_PCG_DIAG_BAD_SETTINGS, AGES_PCG_NONE,
                    "a parameter override at offset %u could not be applied", offset);
    return ok;
}

int32_t node_seed(int32_t seed, int32_t generator_seed) { return effective_node_seed(true, seed, generator_seed); }

}  // namespace

void register_nodes(NodeRegistry& r)
{
    nodes::add_io_nodes(r);
    nodes::add_sampler_nodes(r);
    nodes::add_point_nodes(r);
    nodes::add_spawner_nodes(r);
    nodes::add_modifier_nodes(r);
    nodes::add_pair_nodes(r);
    nodes::add_spatial_nodes(r);
    nodes::add_spline_nodes(r);
    nodes::add_raycast_nodes(r);
    nodes::add_volume_mesh_nodes(r);
    nodes::add_attribute_nodes(r);
    nodes::add_tag_flow_nodes(r);
    nodes::add_maths_nodes(r);
    r.apply_override = &apply_override;
    r.priority = &priority_distance_direction;
    r.node_seed = &node_seed;
}

}  // namespace pcg
}  // namespace ages
