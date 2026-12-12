// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// View planning: residency follows the camera, pages exist near surfaces only,
// a still scene settles, and moving something redoes its pages.
#include "sdf_test.hpp"

using namespace test;

namespace {

struct Frame {
    ages_sdf_frame_counts counts = {};
    std::vector<ages_sdf_page_job> jobs;
    std::vector<ages_sdf_gpu_object> objects;
    std::vector<ages_sdf_word_write> table;
    ages_sdf_gpu_constants constants = {};
};

ages_sdf_view make_view(const Plugin& p, ages_sdf_scene s)
{
    ages_sdf_view_desc d = {};
    d.size = sizeof(d);
    CHECK(p.api->default_view_desc(p.ctx, &d) == AGES_OK);
    d.view_distance = 40.0f;
    d.atlas_bricks_xy = 16;
    d.atlas_max_bricks_z = 16;
    ages_sdf_view view = {};
    CHECK(p.api->view_create(p.ctx, s, &d, &view) == AGES_OK);
    return view;
}

Frame frame(const Plugin& p, ages_sdf_scene s, ages_sdf_view view, float x)
{
    Frame f;
    ages_sdf_frame_input in = {};
    in.size = sizeof(in);
    in.version = AGES_SDF_FRAME_INPUT_VERSION;
    in.camera_position[0] = x;
    f.counts.size = sizeof(f.counts);
    f.counts.version = AGES_SDF_FRAME_COUNTS_VERSION;
    CHECK(p.api->view_prepare(p.ctx, s, view, &in, &f.counts) == AGES_OK);
    const ages_sdf_frame_counts& c = f.counts;
    f.objects.resize(c.objects);
    f.jobs.resize(c.page_jobs);
    f.table.resize(c.page_table_writes);
    std::vector<ages_sdf_gpu_asset_mip> mips(c.asset_mips);
    std::vector<ages_sdf_word_write> words(c.indirection_writes);
    std::vector<ages_sdf_brick_upload> uploads(c.brick_uploads);
    std::vector<uint8_t> bytes(size_t(c.brick_uploads) * AGES_SDF_BRICK_BYTES);
    std::vector<uint32_t> page_objects(c.page_objects);
    ages_sdf_frame_buffers b = {};
    b.size = sizeof(b);
    b.version = AGES_SDF_FRAME_BUFFERS_VERSION;
    b.objects = {f.objects.data(), f.objects.size(), sizeof(ages_sdf_gpu_object), 0};
    b.asset_mips = {mips.data(), mips.size(), sizeof(ages_sdf_gpu_asset_mip), 0};
    b.indirection_writes = {words.data(), words.size(), sizeof(ages_sdf_word_write), 0};
    b.brick_uploads = {uploads.data(), uploads.size(), sizeof(ages_sdf_brick_upload), 0};
    b.brick_data = {bytes.data(), bytes.size(), 1, 0};
    b.page_table_writes = {f.table.data(), f.table.size(), sizeof(ages_sdf_word_write), 0};
    b.page_jobs = {f.jobs.data(), f.jobs.size(), sizeof(ages_sdf_page_job), 0};
    b.page_objects = {page_objects.data(), page_objects.size(), sizeof(uint32_t), 0};
    CHECK(p.api->view_write(p.ctx, s, view, &b, &f.constants) == AGES_OK);
    for (const ages_sdf_page_job& j : f.jobs) CHECK(j.object_offset + j.object_count <= page_objects.size());
    return f;
}

}  // namespace

int main()
{
    section("mips follow the camera and a still scene settles", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, box(1.0f)));
        add_instance(p, s, instance_desc(m, {0, 0, 0}));
        const ages_sdf_view view = make_view(p, s);
        const Frame far_frame = frame(p, s, view, 1000.0f);
        CHECK(far_frame.objects.size() == 1 && far_frame.objects[0].info.y == 1);
        const Frame near_frame = frame(p, s, view, 0.0f);
        CHECK(near_frame.objects[0].info.y == 3);
        for (int i = 0; i < 8; ++i) frame(p, s, view, 0.0f);
        const Frame still = frame(p, s, view, 0.0f);
        CHECK(still.counts.brick_uploads == 0);
        CHECK(still.counts.page_jobs == 0);
        CHECK(still.counts.page_table_writes == 0);
    });

    section("pages only near the surface, redone when it moves", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_mesh m = add_mesh(p, s, bake(p, box(1.0f)));
        const ages_sdf_instance i = add_instance(p, s, instance_desc(m, {0, 0, 0}));
        const ages_sdf_view view = make_view(p, s);
        const Frame first = frame(p, s, view, 0.0f);
        CHECK(first.counts.page_jobs > 0);
        CHECK(first.counts.page_jobs < 2000);
        for (int k = 0; k < 8; ++k) frame(p, s, view, 0.0f);
        const ages_sdf_instance_desc moved = instance_desc(m, {3, 0, 0});
        CHECK(p.api->instances_update(p.ctx, s, &i, &moved, 1) == AGES_OK);
        CHECK(p.api->scene_commit(p.ctx, s) == AGES_OK);
        uint32_t jobs = 0;
        for (int k = 0; k < 8; ++k) jobs += frame(p, s, view, 0.0f).counts.page_jobs;
        CHECK(jobs > 0);
    });

    section("write without a fresh plan is refused", [] {
        Plugin p;
        const ages_sdf_scene s = scene(p);
        const ages_sdf_view view = make_view(p, s);
        ages_sdf_frame_buffers b = {};
        b.size = sizeof(b);
        b.version = AGES_SDF_FRAME_BUFFERS_VERSION;
        ages_sdf_gpu_constants c = {};
        CHECK(p.api->view_write(p.ctx, s, view, &b, &c) == AGES_ERR_STATE);
    });
    return done();
}
