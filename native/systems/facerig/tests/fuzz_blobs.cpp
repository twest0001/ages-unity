// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Truncations and bit flips of cooked blobs and of file bytes: an error or a
// usable rig, never a crash. Run under the clang sanitizer preset too.
#include "synthetic_rig.hpp"

namespace {

// The blob's content hash (FNV-1a 64 of everything after the asset header), so a
// flipped byte reaches the structural checks behind it.
void rehash(test::Bytes& b)
{
    if (b.size() < sizeof(ages_asset_header)) return;
    ages_asset_header h;
    memcpy(&h, b.data(), sizeof(h));
    uint64_t x = 14695981039346656037ull;
    for (size_t i = sizeof(h); i < b.size(); ++i) x = (x ^ b[i]) * 1099511628211ull;
    h.content_hash = x;
    h.total_size = b.size();
    memcpy(b.data(), &h, sizeof(h));
}

void try_rig(const test::Plugin& p, const test::Bytes& blob)
{
    if (p.add(9, blob) != AGES_OK) return;
    const ages_facerig_rig_info info = p.info(9);
    ages_facerig_instance_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_FACERIG_INSTANCE_DESC_VERSION;
    d.rig = 9;
    ages_facerig_instance h = {};
    if (p.api->instance_create(p.ctx, &d, &h) == AGES_OK) {
        std::vector<float> gui(info.gui_count + 1, 0.5f), back(info.gui_count + 1);
        test::Output out(info);
        for (uint32_t lod = 0; lod < info.lod_count; ++lod) {
            CHECK(p.api->instance_set_lod(p.ctx, h, lod) == AGES_OK);
            out.evaluate(p, h, AGES_FACERIG_FRAME_INPUT_GUI, gui.data());
        }
        uint32_t n = 0;
        p.api->raw_to_gui(p.ctx, h, back.data(), uint32_t(back.size()), &n);
        CHECK(p.api->instance_destroy(p.ctx, h) == AGES_OK);
    }
    CHECK(p.api->asset_unregister(p.ctx, 9) == AGES_OK);
}

void damage(const test::Plugin& p, const test::Bytes& good, uint64_t seed)
{
    test::g_quiet = true;
    test::Random rng(seed);
    for (int i = 0; i < 10000; ++i) {
        test::Bytes b = good;
        if (i % 4 == 0) {
            b.resize(rng.below(uint32_t(b.size())));
        } else {
            for (uint32_t k = 0; k <= rng.below(3); ++k) b[rng.below(uint32_t(b.size()))] ^= uint8_t(1u << rng.below(8));
        }
        if (i % 2) rehash(b);
        if (!b.empty()) try_rig(p, b);
    }
    test::g_quiet = false;
    try_rig(p, good);
}

void blobs()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    damage(p, p.cook(rig.desc()), 23);
}

// The small rig plus an interpolative pose driver on its first raw control.
void pose_driver_blobs()
{
    test::Plugin p;
    test::SyntheticRig rig = test::small_rig();
    ages_facerig_rig_desc d = rig.desc();
    const uint16_t input = 0, list[2] = {0, 1}, control = 4; // 3 raw + 1 corrective
    const float targets[2] = {0.0f, 1.0f}, weight = 1.0f;
    const ages_facerig_pose poses[2] = {{1.0f, 0, 1, 0, nullptr, &control, &weight},
                                        {1.0f, 1, 1, 0, &input, &control, &weight}};
    ages_facerig_pose_solver solver = {};
    solver.input_count = 1;
    solver.pose_count = 2;
    solver.inputs = &input;
    solver.poses = list;
    solver.targets = targets;
    solver.solver_type = AGES_FACERIG_POSE_INTERPOLATIVE;
    solver.weight_function = AGES_FACERIG_KERNEL_GAUSSIAN;
    solver.radius = 1.0f;
    const uint32_t lods[3] = {1, 1, 0};
    d.pose_control_count = 1;
    d.pose_solver_count = 1;
    d.driver_pose_count = 2;
    d.pose_solvers = &solver;
    d.poses = poses;
    d.lod_pose_solver_counts = lods;
    damage(p, p.cook(d), 31);
}

void files()
{
    test::Plugin p;
    test::g_quiet = true;
    test::Random rng(29);
    for (int i = 0; i < 10000; ++i) {
        std::vector<uint8_t> b(1u + rng.below(512));
        for (uint8_t& c : b) c = uint8_t(rng.u64());
        if (i % 2 && b.size() >= 3) memcpy(b.data(), "DNA", 3);
        test::Bytes out;
        const ages_writer w = {&out, test::write_bytes};
        CHECK(p.api->dna_cook(p.ctx, b.data(), b.size(), nullptr, &w) < 0);
        CHECK(out.empty());
    }
    test::g_quiet = false;
}

}  // namespace

int main()
{
    test::section("damaged cooked blobs", blobs);
    test::section("damaged pose driver blobs", pose_driver_blobs);
    test::section("damaged rig files", files);
    CHECK(test::g_live == 0);
    return test::done();
}
