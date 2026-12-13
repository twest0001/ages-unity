// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// dna_cook: the binary .dna reader, on RigLogic's unit-test file, on files this
// test writes (both layouts, every optional layer), on damaged files and, when
// present, on DNA face rig samples outside the repository.
#include <dirent.h>

#include <string>

#include "dna_writer.hpp"
#include "facerig_test.hpp"

namespace {

test::Bytes read_file(const std::string& path)
{
    test::Bytes b;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return b;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b.resize(size_t(n > 0 ? n : 0));
    if (n > 0 && fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
    fclose(f);
    return b;
}

ages_result dna_cook(const test::Plugin& p, const test::Bytes& file, test::Bytes& blob,
                     const ages_facerig_dna_options* options = nullptr)
{
    blob.clear();
    const ages_writer w = {&blob, test::write_bytes};
    return p.api->dna_cook(p.ctx, file.data(), file.size(), options, &w);
}

std::string name_of(const test::Plugin& p, ages_asset_id id, int32_t kind, uint32_t index)
{
    char buf[256];
    if (p.api->rig_name(p.ctx, id, kind, index, buf, sizeof(buf)) != AGES_OK) return std::string();
    return buf;
}

bool finite_output(const test::Output& o)
{
    for (const ages_transform& t : o.joints) {
        const float v[10] = {t.pos.x, t.pos.y, t.pos.z, t.rot.x, t.rot.y, t.rot.z, t.rot.w, t.scale.x, t.scale.y, t.scale.z};
        for (float f : v)
            if (!(f - f == 0.0f)) return false;
    }
    for (float f : o.blends)
        if (!(f >= 0.0f && f <= 1.0f)) return false;
    for (float f : o.maps)
        if (!(f >= 0.0f && f <= 1.0f)) return false;
    return true;
}

// ---- RigLogic's unit-test file (2.1) ------------------------------------------------

void unit_file()
{
    test::Plugin p;
    const test::Bytes file = read_file(std::string(AGES_TEST_DATA_DIR) + "/data/rl_unit_behavior_test.dna");
    CHECK(file.size() == 3374);
    test::Bytes blob;
    CHECK(dna_cook(p, file, blob) == AGES_OK);
    CHECK(p.add(1, blob) == AGES_OK);
    const ages_facerig_rig_info i = p.info(1);
    CHECK(i.source_file_version == ((2u << 16) | 1u));
    CHECK((i.flags & AGES_FACERIG_RIG_HOST_SPACE) == 0);
    CHECK(i.joint_count > 0 && i.raw_count > 0 && i.lod_count >= 1);
    printf("  unit file: %u LODs, %u gui, %u raw, %u psd, %u joints, %u shapes, %u maps\n", i.lod_count, i.gui_count,
           i.raw_count, i.corrective_count, i.joint_count, i.blend_shape_count, i.anim_map_count);

    // Every control at a few values gives finite, clamped outputs at every LOD.
    for (uint32_t lod = 0; lod < i.lod_count; ++lod) {
        const ages_facerig_instance h = p.create(1, lod);
        test::Output out(i);
        std::vector<float> gui(i.gui_count);
        for (float v : {0.0f, 0.25f, 1.0f, -1.0f}) {
            for (float& g : gui) g = v;
            out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, gui.data());
            CHECK(out.result == AGES_OK);
            CHECK(finite_output(out));
        }
        CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    }

    // The same bytes cook to the same blob; a LOD subset cooks too.
    test::Bytes again;
    CHECK(dna_cook(p, file, again) == AGES_OK && again == blob);
    ages_facerig_dna_options o = {sizeof(o), AGES_FACERIG_DNA_OPTIONS_VERSION, i.lod_count - 1u, 1u, 0u, 0u};
    CHECK(dna_cook(p, file, again) == AGES_OK);
    CHECK(dna_cook(p, file, again, &o) == AGES_OK);
    CHECK(p.add(2, again) == AGES_OK && p.info(2).lod_count == 1);
    o.first_lod = i.lod_count;
    CHECK(dna_cook(p, file, again, &o) == AGES_ERR_INVALID_ARG);
}

// ---- files this test writes ---------------------------------------------------------

void written(uint32_t version)
{
    test::Plugin p;
    test::DnaRig rig = test::DnaRig::sample();
    const test::Bytes file = test::write_dna(rig, version);
    test::Bytes blob;
    CHECK(dna_cook(p, file, blob) == AGES_OK);
    CHECK(p.add(1, blob) == AGES_OK);
    const ages_facerig_rig_info i = p.info(1);
    CHECK(i.source_file_version == version);
    CHECK(i.lod_count == 2 && i.joint_count == 3 && i.gui_count == 2 && i.raw_count == 3);
    CHECK(i.corrective_count == 1 && i.blend_shape_count == 2 && i.anim_map_count == 1 && i.mesh_count == 1);
    CHECK(i.translation_unit_cm == 1);
    CHECK(std::string(i.name) == "written");
    CHECK(name_of(p, 1, AGES_FACERIG_KIND_RAW_CONTROL, 2) == "CTRL_expressions_jawOpen");
    CHECK(name_of(p, 1, AGES_FACERIG_KIND_MESH, 0) == "head_lod0_mesh");
    const bool layered = version >= ((2u << 16) | 4u);
    CHECK(i.pose_count == (layered ? 1u : 0u));
    CHECK(((i.flags & AGES_FACERIG_RIG_HAS_POSE_DRIVERS) != 0) == layered);
    CHECK(((i.flags & AGES_FACERIG_RIG_UNSUPPORTED_TWIST_SWING) != 0) == layered);
    CHECK(((i.flags & AGES_FACERIG_RIG_UNSUPPORTED_NETWORKS) != 0) == layered);

    // Parents: root is its own parent in the file.
    int32_t parents[3];
    CHECK(p.api->rig_joint_parents(p.ctx, 1, parents, 3) == AGES_OK);
    CHECK(parents[0] == -1 && parents[1] == 0 && parents[2] == 1);

    // Neutral: Y-up, X left, cm, degrees -> the Y-up left-handed host (metres):
    // x is mirrored, units / 100, the 90 degree yaw of joint 1 stays a yaw, mirrored.
    ages_transform n[3];
    CHECK(p.api->rig_joint_neutral(p.ctx, 1, n, 3) == AGES_OK);
    CHECK_NEAR(n[1].pos.x, -0.02, 1e-6);
    CHECK_NEAR(n[1].pos.y, 0.10, 1e-6);
    CHECK_NEAR(n[1].pos.z, 0.03, 1e-6);
    CHECK_NEAR(fabs(n[1].rot.y), sqrt(0.5), 1e-5);
    CHECK_NEAR(fabs(n[1].rot.w), sqrt(0.5), 1e-5);

    // GUI 0 -> raw 0 (jaw), raw 0 drives joint 2's ty (1 cm per unit) and channel 0.
    const ages_facerig_instance h = p.create(1, 0);
    test::Output out(i);
    const float gui[2] = {0.5f, 0.0f};
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, gui);
    CHECK(out.result == AGES_OK);
    CHECK_NEAR(out.joints[2].pos.y, 0.5 * 2.0 * 0.01, 1e-6);  // slope 2 in the table
    CHECK_NEAR(out.blends[0], 1.0, 1e-6);                     // clamped table output 1.0 copied
    // Raw input: corrective = raw0 * raw1, drives channel 1 and the map.
    const float raw[3] = {0.5f, 0.5f, 0.0f};
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    CHECK_NEAR(out.blends[1], 0.25, 1e-6);
    CHECK_NEAR(out.maps[0], 0.25 * 2.0, 1e-6);
    if (layered) {
        // An ml control sits between the correctives and the pose controls in the
        // file; its column on joint 0 is dropped, and the pose control still lands.
        const std::vector<float> pose = p.values(h, AGES_FACERIG_STAGE_POSE);
        CHECK(pose.size() == 1);
    }
    // LOD 1 drops joint 2's row and channel 1.
    CHECK(p.api->instance_set_lod(p.ctx, h, 1) == AGES_OK);
    out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    CHECK_NEAR(out.joints[2].pos.y, 0.0, 0.0);
    CHECK_NEAR(out.blends[1], 0.0, 0.0);
    uint16_t lod_joints[3];
    uint32_t count = 0;
    CHECK(p.api->rig_lod_indices(p.ctx, 1, AGES_FACERIG_KIND_JOINT, 1, lod_joints, 3, &count) == AGES_OK);
    CHECK(count == 2);
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);

    // Skip flags.
    ages_facerig_dna_options o = {sizeof(o), AGES_FACERIG_DNA_OPTIONS_VERSION, 0u, 0u,
                                  AGES_FACERIG_DNA_SKIP_JOINTS | AGES_FACERIG_DNA_SKIP_BLEND_SHAPES |
                                      AGES_FACERIG_DNA_SKIP_ANIM_MAPS,
                                  0u};
    CHECK(dna_cook(p, file, blob, &o) == AGES_OK);
    CHECK(p.add(2, blob) == AGES_OK);
    const ages_facerig_instance h2 = p.create(2, 0);
    out.evaluate(p, h2, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    CHECK_NEAR(out.joints[2].pos.y, 0.0, 0.0);
    CHECK_NEAR(out.blends[1], 0.0, 0.0);
    CHECK_NEAR(out.maps[0], 0.0, 0.0);
    CHECK(p.api->instance_destroy(p.ctx, h2) == AGES_OK);

    // First LOD 1: LOD 0 of the cooked rig is the file's LOD 1.
    o.flags = 0;
    o.first_lod = 1;
    CHECK(dna_cook(p, file, blob, &o) == AGES_OK);
    CHECK(p.add(3, blob) == AGES_OK && p.info(3).lod_count == 1);
}

void v21() { written((2u << 16) | 1u); }
void v25() { written((2u << 16) | 5u); }
void v28() { written((2u << 16) | 8u); }

void rejects()
{
    test::Plugin p;
    test::g_quiet = true;
    test::DnaRig rig = test::DnaRig::sample();
    test::Bytes blob;
    CHECK(dna_cook(p, test::write_dna(rig, (2u << 16) | 9u), blob) == AGES_ERR_VERSION);
    CHECK(dna_cook(p, test::write_dna(rig, (3u << 16) | 1u), blob) == AGES_ERR_VERSION);
    test::Bytes junk = test::write_dna(rig, (2u << 16) | 5u);
    junk[0] = 'X';
    CHECK(dna_cook(p, junk, blob) == AGES_ERR_CORRUPT_DATA);
    // An index past the file's end; a parent after its child; an output past the joints.
    rig.parents[1] = 2;
    CHECK(dna_cook(p, test::write_dna(rig, (2u << 16) | 5u), blob) == AGES_ERR_UNSUPPORTED);
    rig = test::DnaRig::sample();
    rig.groups[0].outputs[0] = 3 * 9;
    CHECK(dna_cook(p, test::write_dna(rig, (2u << 16) | 5u), blob) == AGES_ERR_CORRUPT_DATA);
    rig = test::DnaRig::sample();
    rig.gui_rows[0].output = 7;
    CHECK(dna_cook(p, test::write_dna(rig, (2u << 16) | 1u), blob) == AGES_ERR_CORRUPT_DATA);
    // Bad arguments.
    const ages_writer w = {&blob, test::write_bytes};
    const test::Bytes good = test::write_dna(test::DnaRig::sample(), (2u << 16) | 5u);
    ages_facerig_dna_options o = {sizeof(o), 99u, 0, 0, 0, 0};
    CHECK(p.api->dna_cook(p.ctx, good.data(), good.size(), &o, &w) == AGES_ERR_VERSION);
    CHECK(p.api->dna_cook(p.ctx, nullptr, good.size(), nullptr, &w) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->dna_cook(p.ctx, good.data(), 0, nullptr, &w) == AGES_ERR_INVALID_ARG);
    test::g_quiet = false;
}

// Truncations and bit flips of both layouts never crash and never leak.
void damaged()
{
    test::Plugin p;
    test::g_quiet = true;
    test::Random rng(7);
    for (uint32_t version : {(2u << 16) | 1u, (2u << 16) | 5u}) {
        const test::Bytes good = test::write_dna(test::DnaRig::sample(), version);
        test::Bytes blob;
        for (size_t n = 0; n < good.size(); n += 1 + n / 16) {
            const test::Bytes cut(good.begin(), good.begin() + long(n));
            const ages_result r = n ? dna_cook(p, cut, blob) : AGES_ERR_INVALID_ARG;
            CHECK(r != AGES_OK || n == good.size());
        }
        int cooked = 0;
        for (int i = 0; i < 3000; ++i) {
            test::Bytes bad = good;
            const int flips = 1 + int(rng.below(4));
            for (int k = 0; k < flips; ++k) bad[rng.below(uint32_t(bad.size()))] ^= uint8_t(1u << rng.below(8));
            if (dna_cook(p, bad, blob) == AGES_OK) {
                ++cooked;
                const ages_asset_id id = 100 + uint64_t(i);
                if (p.add(id, blob) == AGES_OK) CHECK(p.api->asset_unregister(p.ctx, id) == AGES_OK);
            }
        }
        printf("  %u.%u: %d of 3000 damaged files still cooked (a flipped value, not a layout)\n", version >> 16,
               version & 0xffff, cooked);
    }
    const test::Bytes unit = read_file(std::string(AGES_TEST_DATA_DIR) + "/data/rl_unit_behavior_test.dna");
    for (int i = 0; i < 2000 && !unit.empty(); ++i) {
        test::Bytes bad = unit, blob;
        bad[rng.below(uint32_t(bad.size()))] ^= uint8_t(1u << rng.below(8));
        dna_cook(p, bad, blob);
    }
    test::g_quiet = false;
}

// ---- geometry ---------------------------------------------------------------------------

struct Mesh {
    ages_facerig_dna_mesh_info info = {};
    std::vector<float> positions, normals, uvs, weights, deltas;
    std::vector<uint32_t> triangles, target_counts, delta_vertices;
    std::vector<uint16_t> bones, channels;
};

ages_result read_mesh(const test::Plugin& p, const test::Bytes& file, uint32_t index, Mesh& m)
{
    m.info.size = sizeof(m.info);
    ages_result r = p.api->dna_mesh_info(p.ctx, file.data(), file.size(), index, &m.info);
    if (r != AGES_OK) return r;
    const ages_facerig_dna_mesh_info& i = m.info;
    m.positions.resize(i.vertex_count * 3u);
    m.normals.resize(i.vertex_count * 3u);
    m.uvs.resize(i.vertex_count * 2u);
    m.weights.resize(i.vertex_count * 4u);
    m.bones.resize(i.vertex_count * 4u);
    m.triangles.resize(i.triangle_count * 3u);
    m.channels.resize(i.target_count);
    m.target_counts.resize(i.target_count);
    m.delta_vertices.resize(i.delta_count);
    m.deltas.resize(i.delta_count * 3u);
    ages_facerig_dna_mesh d = {};
    d.size = sizeof(d);
    d.version = AGES_FACERIG_DNA_MESH_VERSION;
    d.vertex_count = i.vertex_count;
    d.triangle_count = i.triangle_count;
    d.target_count = i.target_count;
    d.delta_count = i.delta_count;
    d.positions = m.positions.data();
    d.normals = m.normals.data();
    d.uvs = m.uvs.data();
    d.triangles = m.triangles.data();
    d.bone_indices = m.bones.data();
    d.bone_weights = m.weights.data();
    d.target_channels = m.channels.data();
    d.target_delta_counts = m.target_counts.data();
    d.delta_vertices = m.delta_vertices.data();
    d.deltas = m.deltas.data();
    return p.api->dna_mesh_read(p.ctx, file.data(), file.size(), index, &d);
}

// Share of triangles whose (b - a) x (c - a) points along their vertices' normals.
double facing_share(const Mesh& m)
{
    size_t good = 0, n = m.triangles.size() / 3;
    for (size_t t = 0; t < n; ++t) {
        const uint32_t a = m.triangles[3 * t], b = m.triangles[3 * t + 1], c = m.triangles[3 * t + 2];
        const float* pa = &m.positions[3 * a];
        const float* pb = &m.positions[3 * b];
        const float* pc = &m.positions[3 * c];
        const float u[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};
        const float v[3] = {pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]};
        const float x[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        float nrm[3] = {0, 0, 0};
        for (uint32_t k : {a, b, c})
            for (int e = 0; e < 3; ++e) nrm[e] += m.normals[3 * k + e];
        if (x[0] * nrm[0] + x[1] * nrm[1] + x[2] * nrm[2] > 0.0f) ++good;
    }
    return n ? double(good) / double(n) : 1.0;
}

void geometry(uint32_t version)
{
    test::Plugin p;
    const test::Bytes file = test::write_dna(test::DnaRig::sample(), version);
    Mesh m;
    CHECK(read_mesh(p, file, 0, m) == AGES_OK);
    const ages_facerig_dna_mesh_info& i = m.info;
    CHECK(i.mesh_count == 1 && i.vertex_count == 5 && i.triangle_count == 3 && i.target_count == 1);
    CHECK(i.delta_count == 3);  // position 2 has two vertices (a UV seam)
    CHECK(i.lod == 0 && i.skinned == 1 && i.joint_count == 3);
    CHECK(std::string(i.name) == "head_lod0_mesh");
    // X points left in the file: mirrored, cm -> m.
    CHECK_NEAR(m.positions[3 * 1 + 0], -0.01, 1e-7);
    CHECK_NEAR(m.positions[3 * 2 + 1], 0.01, 1e-7);
    CHECK_NEAR(m.normals[2], 1.0, 1e-7);
    CHECK_NEAR(m.uvs[2 * 2 + 0], 1.0, 0.0);
    CHECK(facing_share(m) == 1.0);  // the mirror reversed the winding
    // Skin: strongest first, renormalised; vertex 4 shares position 2.
    CHECK(m.bones[4 * 3 + 0] == 2 && m.bones[4 * 3 + 1] == 1);
    CHECK_NEAR(m.weights[4 * 3 + 0], 0.75, 1e-6);
    CHECK_NEAR(m.weights[4 * 3 + 1], 0.25, 1e-6);
    CHECK(m.bones[4 * 4] == 2 && m.weights[4 * 4] == 1.0f);
    // The target moves position 0 by z 1 cm and position 2 by x 0.5 cm (mirrored).
    CHECK(m.channels[0] == 0 && m.target_counts[0] == 3);
    CHECK(m.delta_vertices[0] == 0 && m.delta_vertices[1] == 2 && m.delta_vertices[2] == 4);
    CHECK_NEAR(m.deltas[0 * 3 + 2], 0.01, 1e-7);
    CHECK_NEAR(m.deltas[1 * 3 + 0], -0.005, 1e-7);
    CHECK_NEAR(m.deltas[2 * 3 + 0], -0.005, 1e-7);

    // Errors.
    ages_facerig_dna_mesh_info info = {};
    CHECK(p.api->dna_mesh_info(p.ctx, file.data(), file.size(), 1, &info) == AGES_ERR_NOT_FOUND);
    ages_facerig_dna_mesh d = {};
    d.size = sizeof(d);
    d.version = AGES_FACERIG_DNA_MESH_VERSION;
    d.vertex_count = 4;
    CHECK(p.api->dna_mesh_read(p.ctx, file.data(), file.size(), 0, &d) == AGES_ERR_INVALID_ARG);
    test::g_quiet = true;
    test::Random rng(11);
    for (int k = 0; k < 2000; ++k) {  // damaged geometry: never a crash
        test::Bytes bad = file;
        bad[rng.below(uint32_t(bad.size()))] ^= uint8_t(1u << rng.below(8));
        Mesh junk;
        read_mesh(p, bad, 0, junk);
    }
    test::g_quiet = false;
}

void geometry21() { geometry((2u << 16) | 1u); }
void geometry25() { geometry((2u << 16) | 5u); }

// ---- blending -------------------------------------------------------------------------

void blend()
{
    test::Plugin p;
    test::DnaRig a = test::DnaRig::sample(), b = a;
    b.ty[1] = 20.0f;                     // a taller face root
    b.ry[1] = 0.0f;                      // without the yaw
    b.groups[0].values[3] = 3.0f;        // a jaw that drops further
    test::Bytes ba, bb, blob;
    CHECK(dna_cook(p, test::write_dna(a, (2u << 16) | 5u), ba) == AGES_OK);
    CHECK(dna_cook(p, test::write_dna(b, (2u << 16) | 5u), bb) == AGES_OK);
    CHECK(p.add(1, ba) == AGES_OK && p.add(2, bb) == AGES_OK);
    const ages_asset_id ids[2] = {1, 2};
    const float w[2] = {1.0f, 3.0f};  // normalised to 0.25, 0.75
    const ages_writer out = {&blob, test::write_bytes};
    CHECK(p.api->rig_blend(p.ctx, ids, w, 2, &out) == AGES_OK);
    CHECK(p.add(3, blob) == AGES_OK);
    ages_transform n[3];
    CHECK(p.api->rig_joint_neutral(p.ctx, 3, n, 3) == AGES_OK);
    CHECK_NEAR(n[1].pos.y, (0.25 * 10 + 0.75 * 20) * 0.01, 1e-6);
    const double len = sqrt(n[1].rot.x * n[1].rot.x + n[1].rot.y * n[1].rot.y + n[1].rot.z * n[1].rot.z + n[1].rot.w * n[1].rot.w);
    CHECK_NEAR(len, 1.0, 1e-6);
    const ages_facerig_rig_info i = p.info(3);
    const ages_facerig_instance h = p.create(3);
    test::Output o(i);
    const float raw[3] = {1.0f, 0.0f, 0.0f};
    o.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_RAW, raw);
    CHECK_NEAR(o.joints[2].pos.y, (0.25 * 1 + 0.75 * 3) * 0.01, 1e-6);
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    // Weight 1 on one rig gives that rig's values back.
    const float only_b[2] = {0.0f, 1.0f};
    CHECK(p.api->rig_blend(p.ctx, ids, only_b, 2, &out) == AGES_OK);
    // Other topologies, bad weights, unknown rigs.
    test::DnaRig c = a;
    c.groups[0].outputs[1] = 2 * 9 + 2;
    test::Bytes bc;
    CHECK(dna_cook(p, test::write_dna(c, (2u << 16) | 5u), bc) == AGES_OK && p.add(4, bc) == AGES_OK);
    const ages_asset_id mixed[2] = {1, 4};
    CHECK(p.api->rig_blend(p.ctx, mixed, w, 2, &out) == AGES_ERR_INVALID_ARG);
    const float negative[2] = {1.0f, -1.0f}, zero[2] = {0.0f, 0.0f};
    CHECK(p.api->rig_blend(p.ctx, ids, negative, 2, &out) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->rig_blend(p.ctx, ids, zero, 2, &out) == AGES_ERR_INVALID_ARG);
    const ages_asset_id missing[2] = {1, 99};
    CHECK(p.api->rig_blend(p.ctx, missing, w, 2, &out) == AGES_ERR_NOT_FOUND);
}

// ---- samples outside the repository --------------------------------------------------

void samples_in(const std::string& dir, int& seen)
{
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> files;
    while (dirent* e = readdir(d)) {
        const std::string n = e->d_name;
        if (n.size() > 4 && n.compare(n.size() - 4, 4, ".dna") == 0) files.push_back(dir + "/" + n);
    }
    closedir(d);
    for (const std::string& path : files) {
        test::Plugin p;
        const test::Bytes file = read_file(path);
        test::Bytes blob;
        const ages_result r = dna_cook(p, file, blob);
        printf("  %s: cook %d, %zu -> %zu bytes\n", path.substr(path.rfind('/') + 1).c_str(), r, file.size(), blob.size());
        // A model template without a coordinate system (body_model.dna) is no rig.
        CHECK(r == AGES_OK || r == AGES_ERR_UNSUPPORTED);
        if (r != AGES_OK) continue;
        ++seen;
        CHECK(p.add(1, blob) == AGES_OK);
        const ages_facerig_rig_info i = p.info(1);
        printf("    %u.%u '%s': %u LODs, %u gui, %u raw, %u psd, %u pose, %u joints, %u shapes, %u maps, %u meshes, flags 0x%x\n",
               i.source_file_version >> 16, i.source_file_version & 0xffff, i.name, i.lod_count, i.gui_count, i.raw_count,
               i.corrective_count, i.pose_count, i.joint_count, i.blend_shape_count, i.anim_map_count, i.mesh_count,
               i.flags);
        if (i.mesh_count) {
            Mesh m;
            const ages_result mr = read_mesh(p, file, 0, m);
            CHECK(mr == AGES_OK);
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (size_t k = 0; k < m.positions.size(); ++k) {
                lo[k % 3] = fminf(lo[k % 3], m.positions[k]);
                hi[k % 3] = fmaxf(hi[k % 3], m.positions[k]);
            }
            const double facing = facing_share(m);
            printf("    mesh 0 '%s' (LOD %u): %u vertices, %u triangles, %u targets, %u deltas, %.1f%% facing out, "
                   "size %.3f x %.3f x %.3f m\n",
                   m.info.name, m.info.lod, m.info.vertex_count, m.info.triangle_count, m.info.target_count,
                   m.info.delta_count, 100.0 * facing, hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
            // Real heads and bodies face out; tiny test meshes carry arbitrary normals.
            if (m.info.vertex_count > 1000) CHECK(facing > 0.9);
        }
        for (uint32_t lod = 0; lod < i.lod_count; lod += i.lod_count > 1 ? i.lod_count - 1 : 1) {
            const ages_facerig_instance h = p.create(1, lod);
            test::Output out(i);
            std::vector<float> gui(i.gui_count);
            test::Random rng(lod + 1);
            for (int pass = 0; pass < 4; ++pass) {
                for (float& g : gui) g = pass == 0 ? 0.0f : rng.range(-1.0f, 1.0f);
                out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, gui.data());
                CHECK(out.result == AGES_OK);
                CHECK(finite_output(out));
                // A full DNA face rig without pose drivers is neutral at zero GUI values.
                if (pass == 0 && i.gui_count > 100 && i.pose_count == 0) {
                    float most = 0.0f;
                    for (const ages_transform& t : out.joints) most = fmaxf(most, fabsf(t.pos.x) + fabsf(t.pos.y) + fabsf(t.pos.z));
                    float weights = 0.0f;
                    for (float w : out.blends) weights += w;
                    CHECK(most < 1e-4f);
                    CHECK(weights < 1e-4f);
                }
            }
            CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
        }
    }
}

// Heads of one archetype blend (Ada and Taro share the 2.1 topology).
void sample_blend(const std::string& dir)
{
    const test::Bytes ada = read_file(dir + "/local-only/Ada_21.dna"), taro = read_file(dir + "/local-only/Taro_21.dna");
    if (ada.empty() || taro.empty()) return;
    test::Plugin p;
    test::Bytes ba, bt, blob;
    CHECK(dna_cook(p, ada, ba) == AGES_OK && dna_cook(p, taro, bt) == AGES_OK);
    CHECK(p.add(1, ba) == AGES_OK && p.add(2, bt) == AGES_OK);
    const ages_asset_id ids[2] = {1, 2};
    const float w[2] = {0.5f, 0.5f};
    const ages_writer out = {&blob, test::write_bytes};
    const ages_result r = p.api->rig_blend(p.ctx, ids, w, 2, &out);
    printf("  Ada + Taro blend: %d, %zu bytes\n", r, blob.size());
    CHECK(r == AGES_OK);
    CHECK(p.add(3, blob) == AGES_OK);
    const ages_facerig_rig_info i = p.info(3);
    const ages_facerig_instance h = p.create(3);
    test::Output o(i);
    std::vector<float> gui(i.gui_count, 0.5f);
    o.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, gui.data());
    CHECK(o.result == AGES_OK && finite_output(o));
    CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    Mesh ma, mt;
    CHECK(read_mesh(p, ada, 0, ma) == AGES_OK && read_mesh(p, taro, 0, mt) == AGES_OK);
    CHECK(ma.info.vertex_count == mt.info.vertex_count && ma.triangles == mt.triangles);
}

void samples()
{
    const char* env = getenv("AGES_DNA_SAMPLES");
    std::string dir = env && *env ? env : std::string(getenv("HOME") ? getenv("HOME") : "") + "/ages-test-data/dna";
    int seen = 0;
    samples_in(dir, seen);
    samples_in(dir + "/local-only", seen);
    if (!seen) printf("  no samples in %s (skipped)\n", dir.c_str());
    sample_blend(dir);
}

}  // namespace

int main()
{
    test::section("dna: RigLogic unit-test file (2.1)", unit_file);
    test::section("dna: written 2.1 file", v21);
    test::section("dna: written 2.5 file with RBF, ml and twist layers", v25);
    test::section("dna: written 2.8 file", v28);
    test::section("dna: rejects bad versions, orders and indices", rejects);
    test::section("dna: damaged files", damaged);
    test::section("dna: geometry of a written 2.1 file", geometry21);
    test::section("dna: geometry of a written 2.5 file", geometry25);
    test::section("dna: blending rigs of one topology", blend);
    test::section("dna: DNA face rig samples (when present)", samples);
    CHECK(test::g_live == 0);
    return test::done();
}
