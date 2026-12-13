// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/dna/DNA.h (file layout only)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Test-only writer of small binary .dna files, in the 2.1 layout or the indexed
// one (2.2+) with the layers each version has: mlbh and twsw from 2.3/2.4, rbfb
// from 2.4, rbfe from 2.5, dsce from 2.7, face winding from 2.8. The rig it
// writes is DnaRig::sample(); the tests edit it to make bad files.
#pragma once

#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

namespace test {

struct DnaRow {
    uint16_t input, output;
    float from, to, slope, cut;
};

struct DnaGroup {
    std::vector<uint16_t> lods, inputs, outputs, joints;
    std::vector<float> values;  // rows x inputs, row-major
};

struct DnaMesh {
    std::vector<float> px, py, pz, u, v, nx, ny, nz;
    std::vector<uint32_t> layout_pos, layout_uv, layout_normal;
    std::vector<std::vector<uint32_t>> faces;
    uint16_t max_influences = 2;
    std::vector<std::vector<float>> skin_weights;
    std::vector<std::vector<uint16_t>> skin_joints;
    struct Target {
        std::vector<float> dx, dy, dz;
        std::vector<uint32_t> vertices;
        uint16_t channel;
    };
    std::vector<Target> targets;
};

struct DnaRig {
    std::string name;
    uint16_t translation_unit = 0, rotation_unit = 0;  // cm, degrees
    uint16_t axis[3] = {0, 2, 4};                       // left, up, front
    uint16_t lod_count = 2;
    std::vector<std::vector<uint16_t>> lod_joints;      // per LOD
    std::vector<std::string> gui, raw, joints, shapes, maps, meshes, ml;
    std::vector<uint16_t> parents;
    std::vector<float> tx, ty, tz, rx, ry, rz;
    std::vector<DnaRow> gui_rows, map_rows;
    uint16_t psd_count = 0;
    std::vector<uint16_t> psd_rows, psd_cols;
    std::vector<float> psd_values;
    std::vector<DnaGroup> groups;
    std::vector<uint16_t> blend_lods, blend_inputs, blend_outputs, map_lods;
    std::vector<DnaMesh> mesh_data;
    // RBF: one Euclidean solver over raw 1 with two poses writing one pose control.
    bool rbf = true;
    std::vector<uint16_t> solver_inputs, solver_poses;
    std::vector<float> solver_targets;

    static DnaRig sample()
    {
        DnaRig r;
        r.name = "written";
        r.lod_joints = {{0, 1, 2}, {0, 1}};
        r.gui = {"CTRL_C_jaw.ty", "CTRL_L_brow_down.ty"};
        r.raw = {"CTRL_expressions_browDownL", "CTRL_expressions_browDownR", "CTRL_expressions_jawOpen"};
        r.joints = {"root", "FACIAL_C_FacialRoot", "FACIAL_C_Jaw"};
        r.shapes = {"jaw_open", "brow_down_L"};
        r.maps = {"head_wm1_jawOpen"};
        r.meshes = {"head_lod0_mesh"};
        r.ml = {"ml_neck"};
        r.parents = {0, 0, 1};
        r.tx = {0, 2, 0};
        r.ty = {0, 10, -1};
        r.tz = {0, 3, 1};
        r.rx = {0, 0, 0};
        r.ry = {0, 90, 0};
        r.rz = {0, 0, 0};
        r.gui_rows = {{0, 0, -1.0f, 1.0f, 2.0f, 0.0f}, {1, 1, -1.0f, 1.0f, 1.0f, 0.0f}};
        r.psd_count = 1;
        r.psd_rows = {3, 3};  // raw count + 0
        r.psd_cols = {0, 1};
        r.psd_values = {1.0f, 1.0f};
        // Inputs in the file: raw 0-2, psd 3, ml 4, pose 5 (layered versions).
        DnaGroup g;
        g.lods = {2, 1};
        g.outputs = {0 * 9 + 0, 2 * 9 + 1};  // joint 0 tx, joint 2 ty
        g.joints = {0, 2};
        g.inputs = {0, 4, 5};
        g.values = {0.0f, 1.0f, 1.0f,   // joint 0 tx: ml + pose
                    1.0f, 0.0f, 0.0f};  // joint 2 ty: raw 0, 1 cm per unit
        r.groups = {g};
        r.blend_lods = {2, 1};
        r.blend_inputs = {0, 3};
        r.blend_outputs = {0, 1};
        r.map_lods = {1, 1};
        r.map_rows = {{3, 0, 0.0f, 1.0f, 2.0f, 0.0f}};
        r.solver_inputs = {1};
        r.solver_poses = {0, 1};
        r.solver_targets = {0.0f, 1.0f};

        DnaMesh m;  // a unit quad in cm, two triangles' worth as one face
        m.px = {0, 1, 1, 0};
        m.py = {0, 0, 1, 1};
        m.pz = {0, 0, 0, 0};
        m.u = {0, 1, 1, 0};
        m.v = {0, 0, 1, 1};
        m.nx = {0};
        m.ny = {0};
        m.nz = {1};
        m.layout_pos = {0, 1, 2, 3, 2};  // layout 4 shares position 2 (a UV seam)
        m.layout_uv = {0, 1, 2, 3, 0};
        m.layout_normal = {0, 0, 0, 0, 0};
        m.faces = {{0, 1, 2, 3}, {1, 4, 3}};
        m.skin_weights = {{1.0f}, {0.5f, 0.5f}, {1.0f}, {0.25f, 0.75f}};
        m.skin_joints = {{0}, {0, 2}, {2}, {1, 2}};
        m.targets = {{{0.0f, 0.5f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {0, 2}, 0}};
        r.mesh_data = {m};
        return r;
    }
};

struct DnaOut {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v)
    {
        b.push_back(uint8_t(v >> 8));
        b.push_back(uint8_t(v));
    }
    void u32(uint32_t v)
    {
        for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s));
    }
    void f32(float f)
    {
        uint32_t u;
        memcpy(&u, &f, 4);
        u32(u);
    }
    void str(const std::string& s)
    {
        u32(uint32_t(s.size()));
        b.insert(b.end(), s.begin(), s.end());
    }
    void strs(const std::vector<std::string>& v)
    {
        u32(uint32_t(v.size()));
        for (const auto& s : v) str(s);
    }
    void u16s(const std::vector<uint16_t>& v)
    {
        u32(uint32_t(v.size()));
        for (uint16_t x : v) u16(x);
    }
    void u32s(const std::vector<uint32_t>& v)
    {
        u32(uint32_t(v.size()));
        for (uint32_t x : v) u32(x);
    }
    void f32s(const std::vector<float>& v)
    {
        u32(uint32_t(v.size()));
        for (float x : v) f32(x);
    }
    void lod_mapping(const std::vector<std::vector<uint16_t>>& per_lod)
    {
        u32(uint32_t(per_lod.size()));
        for (size_t l = 0; l < per_lod.size(); ++l) u16(uint16_t(l));
        u32(uint32_t(per_lod.size()));
        for (const auto& row : per_lod) u16s(row);
    }
    void put32(size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; ++i) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
    }
    void table(const std::vector<DnaRow>& rows)
    {
        std::vector<uint16_t> in, out;
        std::vector<float> from, to, slope, cut;
        for (const DnaRow& r : rows) {
            in.push_back(r.input);
            out.push_back(r.output);
            from.push_back(r.from);
            to.push_back(r.to);
            slope.push_back(r.slope);
            cut.push_back(r.cut);
        }
        u16s(in);
        u16s(out);
        f32s(from);
        f32s(to);
        f32s(slope);
        f32s(cut);
    }
};

// version = generation << 16 | version. `base` is where the layer starts in the file.
inline void dna_descriptor(DnaOut& o, const DnaRig& r)
{
    o.str(r.name);
    o.u16(0);
    o.u16(0);
    o.u16(30);
    o.u32(1);
    o.str("source");
    o.str("ages test");
    o.u16(r.translation_unit);
    o.u16(r.rotation_unit);
    for (uint16_t a : r.axis) o.u16(a);
    o.u16(r.lod_count);
    o.u16(0);
    o.str("rig");
    o.str("ages");
}

inline void dna_definition(DnaOut& o, const DnaRig& r)
{
    o.lod_mapping(r.lod_joints);
    std::vector<std::vector<uint16_t>> blend(r.lod_count), maps(r.lod_count), meshes(r.lod_count);
    blend[0] = {0, 1};
    maps[0] = {0};
    meshes[0] = {0};
    o.lod_mapping(blend);
    o.lod_mapping(maps);
    o.lod_mapping(meshes);
    o.strs(r.gui);
    o.strs(r.raw);
    o.strs(r.joints);
    o.strs(r.shapes);
    o.strs(r.maps);
    o.strs(r.meshes);
    o.u16s({0, 0});  // mesh -> channel
    o.u16s({0, 1});
    o.u16s(r.parents);
    o.f32s(r.tx);
    o.f32s(r.ty);
    o.f32s(r.tz);
    o.f32s(r.rx);
    o.f32s(r.ry);
    o.f32s(r.rz);
}

// Returns the offsets of controls, joints, blend shapes and maps (2.1 needs them).
inline void dna_behavior(DnaOut& o, const DnaRig& r, bool layered, uint32_t offsets[4])
{
    // Without the ml and pose layers the file has no inputs past the correctives.
    const uint16_t inputs = uint16_t(r.raw.size() + r.psd_count + (layered ? r.ml.size() + 1 : 0));
    offsets[0] = uint32_t(o.b.size());
    o.u16(r.psd_count);
    o.table(r.gui_rows);
    o.u16s(r.psd_rows);
    o.u16s(r.psd_cols);
    o.f32s(r.psd_values);
    offsets[1] = uint32_t(o.b.size());
    o.u16(uint16_t(r.joints.size() * 9));
    o.u16(inputs);
    o.u32(uint32_t(r.groups.size()));
    for (const DnaGroup& g : r.groups) {
        std::vector<uint16_t> in;
        std::vector<float> values;
        for (size_t c = 0; c < g.inputs.size(); ++c) {
            if (g.inputs[c] >= inputs) continue;  // the layers this version lacks
            in.push_back(g.inputs[c]);
        }
        for (size_t row = 0; row < g.outputs.size(); ++row)
            for (size_t c = 0; c < g.inputs.size(); ++c)
                if (g.inputs[c] < inputs) values.push_back(g.values[row * g.inputs.size() + c]);
        o.u16s(g.lods);
        o.u16s(in);
        o.u16s(g.outputs);
        o.f32s(values);
        o.u16s(g.joints);
    }
    offsets[2] = uint32_t(o.b.size());
    o.u16s(r.blend_lods);
    o.u16s(r.blend_inputs);
    o.u16s(r.blend_outputs);
    offsets[3] = uint32_t(o.b.size());
    o.u16s(r.map_lods);
    o.table(r.map_rows);
}

// 2.1: each mesh starts with the absolute offset of the next; later: its size.
inline void dna_geometry(DnaOut& o, const DnaRig& r, bool v21)
{
    o.u32(uint32_t(r.mesh_data.size()));
    for (const DnaMesh& m : r.mesh_data) {
        const size_t slot = o.b.size();
        o.u32(0);
        const size_t base = o.b.size();
        o.f32s(m.px);
        o.f32s(m.py);
        o.f32s(m.pz);
        o.f32s(m.u);
        o.f32s(m.v);
        o.f32s(m.nx);
        o.f32s(m.ny);
        o.f32s(m.nz);
        o.u32s(m.layout_pos);
        o.u32s(m.layout_uv);
        o.u32s(m.layout_normal);
        o.u32(uint32_t(m.faces.size()));
        for (const auto& f : m.faces) o.u32s(f);
        o.u16(m.max_influences);
        o.u32(uint32_t(m.skin_weights.size()));
        for (size_t i = 0; i < m.skin_weights.size(); ++i) {
            o.f32s(m.skin_weights[i]);
            o.u16s(m.skin_joints[i]);
        }
        o.u32(uint32_t(m.targets.size()));
        for (const auto& t : m.targets) {
            o.f32s(t.dx);
            o.f32s(t.dy);
            o.f32s(t.dz);
            o.u32s(t.vertices);
            o.u16(t.channel);
        }
        o.put32(slot, v21 ? uint32_t(o.b.size()) : uint32_t(o.b.size() - base));
    }
}

inline std::vector<uint8_t> write_dna(const DnaRig& r, uint32_t version)
{
    const uint16_t minor = uint16_t(version & 0xffffu);
    const bool v21 = version == ((2u << 16) | 1u);
    DnaOut o;
    o.b = {'D', 'N', 'A'};
    o.u16(uint16_t(version >> 16));
    o.u16(minor);
    if (v21) {
        const size_t table = o.b.size();
        for (int i = 0; i < 8; ++i) o.u32(0);
        uint32_t at[8];
        at[0] = uint32_t(o.b.size());
        dna_descriptor(o, r);
        at[1] = uint32_t(o.b.size());
        dna_definition(o, r);
        at[2] = uint32_t(o.b.size());
        dna_behavior(o, r, false, at + 3);
        at[7] = uint32_t(o.b.size());
        dna_geometry(o, r, true);
        for (int i = 0; i < 8; ++i) o.put32(table + size_t(i) * 4, at[i]);
        o.b.push_back('A');
        o.b.push_back('N');
        o.b.push_back('D');
        return o.b;
    }

    // Layers, each written on its own then placed after the index.
    struct Layer {
        const char* id;
        uint32_t version;
        DnaOut data;
    };
    std::vector<Layer> layers;
    const bool layered = minor >= 4;
    const uint32_t v11 = (1u << 16) | 1u, v10 = 1u << 16;
    layers.push_back({"desc", v11, {}});
    dna_descriptor(layers.back().data, r);
    layers.push_back({"defn", v11, {}});
    dna_definition(layers.back().data, r);
    layers.push_back({"bhvr", v11, {}});
    uint32_t unused[4];
    dna_behavior(layers.back().data, r, layered, unused);
    layers.push_back({"geom", v11, {}});
    dna_geometry(layers.back().data, r, false);
    if (layered) {
        layers.push_back({"mlbh", v10, {}});
        DnaOut& ml = layers.back().data;
        ml.strs(r.ml);
        ml.lod_mapping(std::vector<std::vector<uint16_t>>(r.lod_count));
        ml.u32(0);  // region names
        ml.u32(0);  // region indices
        ml.u32(0);  // networks
        layers.push_back({"rbfb", v10, {}});
        DnaOut& rb = layers.back().data;
        std::vector<std::vector<uint16_t>> solvers(r.lod_count);
        solvers[0] = {0};
        rb.lod_mapping(solvers);
        rb.u32(1);
        const size_t slot = rb.b.size();
        rb.u32(0);
        const size_t base = rb.b.size();
        rb.str("jaw_solver");
        rb.u16s(r.solver_inputs);
        rb.u16s(r.solver_poses);
        rb.f32s(r.solver_targets);
        rb.f32(1.0f);  // radius (degrees; Euclidean ignores the unit after conversion)
        rb.f32(0.0f);
        rb.u16(0);  // additive
        rb.u16(1);  // automatic radius off
        rb.u16(0);  // Euclidean
        rb.u16(0);  // normalise above one
        rb.u16(0);  // Gaussian
        rb.u16(0);  // twist axis X
        rb.put32(slot, uint32_t(rb.b.size() - base));
        rb.u32(2);
        rb.str("jaw_closed");
        rb.f32(1.0f);
        rb.str("jaw_open");
        rb.f32(1.0f);
        if (minor >= 5) {
            layers.push_back({"rbfe", v10, {}});
            DnaOut& ex = layers.back().data;
            const uint16_t pose_control = uint16_t(r.raw.size() + r.psd_count + r.ml.size());
            ex.strs({"pose_jaw"});
            ex.u32(2);
            ex.u16s({});
            ex.u16s({pose_control});
            ex.f32s({0.0f});
            ex.u16s({});
            ex.u16s({pose_control});
            ex.f32s({1.0f});
        }
        layers.push_back({"jbmd", v10, {}});
        DnaOut& jb = layers.back().data;
        jb.u32(uint32_t(r.joints.size()));
        for (size_t j = 0; j < r.joints.size(); ++j) {
            jb.u16(0);
            jb.u16(0);
            jb.u16(0);
        }
        layers.push_back({"twsw", v10, {}});
        DnaOut& tw = layers.back().data;
        tw.u32(1);
        tw.f32s({1.0f});
        tw.u16s({2});
        tw.u16s({0, 1, 2, 0});
        tw.u16(0);
        tw.u32(0);
    }
    if (minor >= 7) {
        layers.push_back({"dsce", v10, {}});
        DnaOut& ds = layers.back().data;
        ds.u32(0);
        ds.u32(1);
        ds.u32(1);
        ds.u32(1);
        if (minor >= 8) ds.u8(0);
    }
    o.u32(uint32_t(layers.size()));
    size_t at = o.b.size() + layers.size() * 16;
    for (const Layer& l : layers) {
        o.u32((uint32_t(uint8_t(l.id[0])) << 24) | (uint32_t(uint8_t(l.id[1])) << 16) | (uint32_t(uint8_t(l.id[2])) << 8) |
              uint32_t(uint8_t(l.id[3])));
        o.u32(l.version);
        o.u32(uint32_t(at));
        o.u32(uint32_t(l.data.b.size()));
        at += l.data.b.size();
    }
    for (const Layer& l : layers) o.b.insert(o.b.end(), l.data.b.begin(), l.data.b.end());
    return o.b;
}

}  // namespace test
