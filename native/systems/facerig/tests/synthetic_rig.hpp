// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rigs built in code for the tests. No third-party rig content.
#pragma once

#include <string>
#include <vector>

#include "facerig_test.hpp"

namespace test {

struct Group {
    std::vector<uint16_t> lod_rows, inputs, outputs;
    std::vector<float> values;  // row-major
};

struct SyntheticRig {
    uint32_t lods = 3;
    std::vector<int32_t> parents;
    std::vector<ages_transform> neutral;
    std::vector<std::string> gui, raw, joint, shape, map;
    std::vector<ages_facerig_map_row> gui_rows, map_rows;
    std::vector<ages_facerig_corrective_term> terms;
    uint32_t correctives = 0;
    std::vector<Group> groups;
    std::vector<ages_facerig_blend_binding> blends;
    std::vector<uint32_t> blend_lods, map_lods;

    // Filled by desc().
    std::vector<const char*> p_gui, p_raw, p_joint, p_shape, p_map;
    std::vector<ages_facerig_joint_group> p_groups;

    static const char** names(const std::vector<std::string>& from, std::vector<const char*>& to)
    {
        to.clear();
        for (const std::string& s : from) to.push_back(s.c_str());
        return to.data();
    }

    // Valid until the rig is changed or destroyed.
    ages_facerig_rig_desc desc()
    {
        p_groups.clear();
        for (const Group& g : groups) {
            ages_facerig_joint_group o = {};
            o.row_count = uint32_t(g.outputs.size());
            o.col_count = uint32_t(g.inputs.size());
            o.lod_row_counts = g.lod_rows.data();
            o.input_indices = g.inputs.data();
            o.output_indices = g.outputs.data();
            o.values = g.values.data();
            p_groups.push_back(o);
        }
        ages_facerig_rig_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_FACERIG_RIG_DESC_VERSION;
        d.lod_count = lods;
        d.joint_count = uint32_t(parents.size());
        d.gui_count = uint32_t(gui.size());
        d.raw_count = uint32_t(raw.size());
        d.corrective_count = correctives;
        d.blend_shape_count = uint32_t(shape.size());
        d.anim_map_count = uint32_t(map.size());
        d.gui_row_count = uint32_t(gui_rows.size());
        d.corrective_term_count = uint32_t(terms.size());
        d.joint_group_count = uint32_t(p_groups.size());
        d.blend_binding_count = uint32_t(blends.size());
        d.map_row_count = uint32_t(map_rows.size());
        d.joint_parents = parents.data();
        d.joint_neutral = neutral.data();
        d.gui_names = names(gui, p_gui);
        d.raw_names = names(raw, p_raw);
        d.joint_names = names(joint, p_joint);
        d.blend_shape_names = names(shape, p_shape);
        d.anim_map_names = names(map, p_map);
        d.gui_rows = gui_rows.data();
        d.corrective_terms = terms.data();
        d.joint_groups = p_groups.data();
        d.blend_bindings = blends.data();
        d.lod_blend_binding_counts = blend_lods.data();
        d.map_rows = map_rows.data();
        d.lod_map_row_counts = map_lods.data();
        return d;
    }
};

inline ages_transform transform(float x, float y, float z, float qx = 0, float qy = 0, float qz = 0, float qw = 1)
{
    ages_transform t = {};
    t.pos = {x, y, z};
    t.rot = {qx, qy, qz, qw};
    t.scale = {1, 1, 1};
    return t;
}

// 2 GUI, 3 raw, 1 corrective, 3 joints, 2 groups (5 rows and 2), 2 shapes, 1 map,
// 3 LODs. Input 3 is the corrective: min(1, 0.5 * jaw_open * brow_up).
inline SyntheticRig small_rig()
{
    SyntheticRig r;
    r.gui = {"ctl_jaw", "ctl_brow"};
    r.raw = {"jaw_open", "brow_up", "brow_down"};
    r.joint = {"head", "jaw", "brow"};
    r.shape = {"shape_jaw", "shape_corrective"};
    r.map = {"map_wrinkle"};
    r.parents = {-1, 0, 0};
    const float h = 0.70710678f;
    r.neutral = {transform(0, 1.5f, 0), transform(0, -0.1f, 0.05f), transform(0, 0.1f, 0.08f, h, 0, 0, h)};
    r.gui_rows = {{0, 0, 0.0f, 1.0f, 1.0f, 0.0f}, {1, 1, 0.0f, 1.0f, 1.0f, 0.0f}, {1, 2, -1.0f, 0.0f, -1.0f, 0.0f}};
    r.correctives = 1;
    r.terms = {{0, 0, 1.0f}, {0, 1, 0.5f}};
    Group a;  // jaw ty, jaw rx, jaw tz, brow ty, head rz
    a.lod_rows = {5, 3, 1};
    a.inputs = {0, 3};
    a.outputs = {10, 12, 11, 19, 5};
    a.values = {-0.02f, -0.004f, 0.4f, 0.1f, 0.003f, 0.001f, 0.006f, 0.0f, 0.05f, 0.02f};
    Group b;  // brow rz, brow sx
    b.lod_rows = {2, 1, 0};
    b.inputs = {1, 2};
    b.outputs = {23, 24};
    b.values = {0.3f, -0.2f, 0.1f, 0.05f};
    r.groups = {a, b};
    r.blends = {{0, 0}, {3, 1}};
    r.blend_lods = {2, 1, 0};
    r.map_rows = {{1, 0, 0.0f, 1.0f, 0.5f, 0.0f}, {2, 0, 0.0f, 1.0f, 0.25f, 0.0f}};
    r.map_lods = {2, 2, 0};
    return r;
}

inline std::string numbered(const char* prefix, uint32_t i) { return std::string(prefix) + std::to_string(i); }

// Seeded: 200 raw, 40 GUI, 50 correctives, 300 joints, 100 shapes, 20 maps.
inline SyntheticRig large_rig(uint64_t seed = 1)
{
    Random rng(seed);
    SyntheticRig r;
    const uint32_t raws = 200, guis = 40, joints = 300, shapes = 100, maps = 20, groups = 6;
    r.correctives = 50;
    for (uint32_t i = 0; i < guis; ++i) r.gui.push_back(numbered("gui_", i));
    for (uint32_t i = 0; i < raws; ++i) r.raw.push_back(numbered("raw_", i));
    for (uint32_t i = 0; i < joints; ++i) {
        r.joint.push_back(numbered("joint_", i));
        r.parents.push_back(i ? int32_t(rng.below(i)) : -1);
        r.neutral.push_back(transform(rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)));
    }
    for (uint32_t i = 0; i < shapes; ++i) r.shape.push_back(numbered("shape_", i));
    for (uint32_t i = 0; i < maps; ++i) r.map.push_back(numbered("map_", i));
    for (uint32_t i = 0; i < guis; ++i)
        r.gui_rows.push_back({uint16_t(i), uint16_t(i * 5), 0.0f, 1.0f, 1.0f, 0.0f});
    for (uint32_t c = 0; c < r.correctives; ++c)
        for (uint32_t t = 0; t < 2 + rng.below(2); ++t)
            r.terms.push_back({uint16_t(c), uint16_t(rng.below(raws)), rng.range(0.5f, 1.5f)});
    for (uint32_t g = 0; g < groups; ++g) {
        Group gr;
        for (uint32_t c = 0; c < 30; ++c) gr.inputs.push_back(uint16_t(rng.below(raws + r.correctives)));
        for (uint32_t j = g; j < joints; j += groups)
            for (uint32_t a = 0; a < 6; ++a) gr.outputs.push_back(uint16_t(j * 9 + a));
        const uint16_t rows = uint16_t(gr.outputs.size());
        gr.lod_rows = {rows, uint16_t(rows / 2), uint16_t(rows / 8)};
        for (uint32_t v = 0; v < rows * gr.inputs.size(); ++v) gr.values.push_back(rng.range(-0.05f, 0.05f));
        r.groups.push_back(gr);
    }
    for (uint32_t i = 0; i < shapes; ++i) r.blends.push_back({uint16_t(rng.below(raws)), uint16_t(i)});
    r.blend_lods = {shapes, shapes / 2, 0};
    for (uint32_t i = 0; i < maps; ++i) r.map_rows.push_back({uint16_t(rng.below(raws)), uint16_t(i), 0.0f, 1.0f, 1.0f, 0.0f});
    r.map_lods = {maps, maps / 2, 0};
    return r;
}

}  // namespace test
