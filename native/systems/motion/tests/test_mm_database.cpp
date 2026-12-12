// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking schemas and databases through the ABI, the cooked features, mirroring
// and the three search modes against brute force.
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "epic/mm/search.hpp"
#include "tests/mm_content.hpp"

using namespace motiontest;
namespace mm = ages::motion::mm;

namespace {

constexpr uint32_t kDims = 4 * (2 + 2 + 2) + 2 * (3 + 3) + 3;

struct Cooked {
    Bytes bytes;
    mm::DatabaseView view;
    explicit Cooked(Library& lib) : bytes(ages::Host(&lib.host.api)) {}
};

void cook(Library& lib, const ages_mm_database_desc& desc, Cooked* out)
{
    const ages_writer w = out->bytes.writer();
    CHECK(lib.api->database_cook(lib.ctx, &desc, &w) == AGES_OK);
    CHECK(mm::database_open(out->bytes.data.data(), out->bytes.data.size(), &out->view) == AGES_OK);
}

void test_cook_and_register()
{
    Library lib;
    const Basis basis{kSpaces[1]};
    register_rig(lib, basis);
    ages_mm_db_entry entries[12];
    register_gaits(lib, basis, entries);
    entries[3].mirror = AGES_MM_MIRROR_BOTH;
    register_schema(lib);

    const ages_mm_database_desc desc = database_desc(entries, 12, AGES_MM_SEARCH_PCA_KDTREE);
    Cooked db(lib);
    cook(lib, desc, &db);
    CHECK(db.view.head->dims == kDims);
    CHECK(db.view.head->entry_count == 12);

    CHECK(lib.api->asset_register(lib.ctx, kDatabaseBase, db.bytes.data.data(), db.bytes.data.size(),
                                  AGES_ASSET_REG_COPY) == AGES_OK);
    ages_mm_database_info info = {};
    info.size = sizeof info;
    info.version = AGES_MM_DATABASE_INFO_VERSION;
    CHECK(lib.api->database_info(lib.ctx, kDatabaseBase, &info) == AGES_OK);
    CHECK(info.pose_count == db.view.head->pose_count && info.feature_dims == kDims);
    printf("gait database: %u poses, %u dims, %u bytes\n", info.pose_count, info.feature_dims,
           unsigned(info.index_bytes));

    // A registered database holds its schema, clips and skeleton.
    CHECK(lib.api->asset_unregister(lib.ctx, kSchemaId) == AGES_ERR_STATE);
    CHECK(lib.api->asset_unregister(lib.ctx, kClipBase) == AGES_ERR_STATE);
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeletonId) == AGES_ERR_STATE);
    CHECK(lib.api->asset_unregister(lib.ctx, kDatabaseBase) == AGES_OK);
    CHECK(lib.api->asset_unregister(lib.ctx, kClipBase) == AGES_OK);

    // Missing clip, damaged and truncated blobs.
    CHECK(lib.api->asset_register(lib.ctx, kDatabaseBase, db.bytes.data.data(), db.bytes.data.size(),
                                  AGES_ASSET_REG_COPY) == AGES_ERR_NOT_FOUND);
    Bytes damaged{ages::Host(&lib.host.api)};
    const ages_writer w = damaged.writer();
    CHECK(w.write(w.user, db.bytes.data.data(), db.bytes.data.size()) == AGES_OK);
    damaged.data[damaged.data.size() / 2] ^= 0x40u;
    CHECK(lib.api->asset_register(lib.ctx, kDatabaseBase + 1, damaged.data.data(), damaged.data.size(),
                                  AGES_ASSET_REG_COPY) == AGES_ERR_CORRUPT_DATA);
    for (uint64_t size : {uint64_t(0), uint64_t(16), uint64_t(64), db.bytes.data.size() - uint64_t(1)}) {
        mm::DatabaseView v;
        CHECK(mm::database_open(db.bytes.data.data(), size, &v) != AGES_OK);
    }

    Bytes out{ages::Host(&lib.host.api)};
    const ages_writer o = out.writer();
    ages_mm_database_desc bad = desc;
    bad.version = 99;
    CHECK(lib.api->database_cook(lib.ctx, &bad, &o) == AGES_ERR_VERSION);
    bad = desc;
    CHECK(lib.api->database_cook(lib.ctx, &bad, &o) == AGES_ERR_NOT_FOUND);  // clip 100 is gone
    CHECK(lib.api->database_cook(lib.ctx, nullptr, &o) == AGES_ERR_INVALID_ARG);

    // A mirror table that is not its own inverse, and a bone out of range.
    int32_t mirror[kBones];
    for (uint32_t i = 0; i < kBones; ++i) mirror[i] = -1;
    mirror[2] = 5;
    ages_mm_channel_desc channel = {};
    channel.kind = AGES_MM_CH_POSITION;
    channel.parent = -1;
    channel.weight = 1.0f;
    channel.bone = kFootL;
    channel.origin_bone = AGES_ANIM_NO_BONE;
    ages_mm_schema_desc s = {};
    s.size = sizeof s;
    s.version = AGES_MM_SCHEMA_DESC_VERSION;
    s.channels = &channel;
    s.channel_count = 1;
    s.mirror_axis = AGES_AXIS_RIGHT;
    s.mirror_bones = mirror;
    CHECK(lib.api->schema_cook(lib.ctx, kSkeletonId, &s, &o) == AGES_ERR_INVALID_ARG);
    s.mirror_bones = nullptr;
    channel.bone = int32_t(kBones);
    CHECK(lib.api->schema_cook(lib.ctx, kSkeletonId, &s, &o) == AGES_ERR_INVALID_ARG);
    channel.bone = kFootL;
    channel.parent = 0;
    CHECK(lib.api->schema_cook(lib.ctx, kSkeletonId, &s, &o) == AGES_ERR_INVALID_ARG);
}

// Pose and trajectory features of a mirrored clip must be found in its
// opposite-handed original.
void test_features_and_mirror()
{
    Library lib;
    const Basis basis{kSpaces[1]};
    register_rig(lib, basis);
    ages_mm_db_entry entries[12];
    register_gaits(lib, basis, entries);
    register_schema(lib);

    const ages_mm_db_entry pair[2] = {entry(kClipBase + 3, AGES_MM_MIRROR_MIRRORED), entry(kClipBase + 4)};
    Cooked db(lib);
    cook(lib, database_desc(pair, 2, AGES_MM_SEARCH_BRUTE_FORCE), &db);
    CHECK(db.view.head->range_count == 2);
    const mm::Range &mirrored = db.view.ranges[0], &original = db.view.ranges[1];
    const uint32_t dims = db.view.head->dims;
    float worst = 0.0f;
    for (uint32_t p = 0; p < mirrored.pose_count; ++p) {
        const float* a = db.view.values + uint64_t(mirrored.first_pose + p) * dims;
        float best = 1.0e30f;
        for (uint32_t q = 0; q < original.pose_count; ++q) {
            const float* b = db.view.values + uint64_t(original.first_pose + q) * dims;
            float most = 0.0f;
            for (uint32_t d = 0; d < dims; ++d) most = fmaxf(most, fabsf(a[d] - b[d]));
            best = fminf(best, most);
        }
        worst = fmaxf(worst, best);
    }
    printf("mirrored strafe against its twin: worst feature difference %g\n", double(worst));
    CHECK(worst < 1.0e-3f);

    // Walking forward: the first dims are the trajectory at -1/3 s (right,
    // forward position; direction; facing), then +1/3, +2/3 and +1 s.
    const ages_mm_db_entry walk = entry(kClipBase + 1);
    Cooked w(lib);
    cook(lib, database_desc(&walk, 1, AGES_MM_SEARCH_BRUTE_FORCE), &w);
    const float* f = w.view.values;
    CHECK(fabsf(f[0]) < 1e-4f && fabsf(f[1] + 0.5f) < 1e-3f);   // 1.5 m/s for -1/3 s
    CHECK(fabsf(f[3] - 1.0f) < 1e-4f && fabsf(f[5] - 1.0f) < 1e-4f);
    CHECK(fabsf(f[18]) < 1e-4f && fabsf(f[19] - 1.5f) < 1e-3f);  // +1 s
}

void test_search()
{
    Library lib;
    const Basis basis{kSpaces[1]};
    register_rig(lib, basis);
    register_schema(lib);
    static ages_mm_db_entry entries[70];
    register_variants(lib, basis, entries, 70);

    const int32_t modes[4] = {AGES_MM_SEARCH_BRUTE_FORCE, AGES_MM_SEARCH_PCA_KDTREE,
                              AGES_MM_SEARCH_PCA_KDTREE, AGES_MM_SEARCH_VPTREE};
    const char* names[4] = {"brute", "PCA/KD 4", "PCA/KD full", "VP-tree"};
    Cooked brute(lib), pca4(lib), full(lib), vp(lib);
    Cooked* dbs[4] = {&brute, &pca4, &full, &vp};
    for (int m = 0; m < 4; ++m) {
        ages_mm_database_desc desc = database_desc(entries, 70, modes[m]);
        if (m == 2) desc.pca_components = kDims;
        cook(lib, desc, dbs[m]);
    }
    const uint32_t dims = brute.view.head->dims, poses = brute.view.head->pose_count;
    CHECK(poses >= 19000);
    printf("search database: %u poses\n", poses);

    static float spread[kDims];
    for (uint32_t d = 0; d < dims; ++d) {
        double mean = 0.0, sq = 0.0;
        for (uint32_t p = 0; p < poses; ++p) mean += brute.view.values[uint64_t(p) * dims + d];
        mean /= poses;
        for (uint32_t p = 0; p < poses; ++p) {
            const double x = brute.view.values[uint64_t(p) * dims + d] - mean;
            sq += x * x;
        }
        spread[d] = float(__builtin_sqrt(sq / poses));
    }

    ages::Rng rng(23);
    uint32_t within[4] = {0, 0, 0, 0}, exact[4] = {0, 0, 0, 0};
    constexpr uint32_t kQueries = 1000;
    static ages::motion::Neighbor neighbors[200];
    static float projected[2 * kDims];
    for (uint32_t i = 0; i < kQueries; ++i) {
        float query[kDims];
        const uint32_t p = rng.next_below(poses);
        for (uint32_t d = 0; d < dims; ++d)
            query[d] = brute.view.values[uint64_t(p) * dims + d] + (rng.next_float() - 0.5f) * spread[d];
        float best_cost = 0.0f;
        for (int m = 0; m < 4; ++m) {
            mm::SearchRequest request = {};
            request.db = &dbs[m]->view;
            request.query = query;
            request.neighbors = neighbors;
            request.projected = projected;
            mm::SearchBest best;
            CHECK(mm::search_database(request, &best));
            const float cost = mm::pose_cost(brute.view, query, uint32_t(best.pose));
            if (m == 0) best_cost = cost;
            // Costs carry a small negative looping bias: compare without it.
            const float bias = brute.view.meta[best.pose].cost_addend;
            const float d = cost - bias, d0 = best_cost - bias;
            if (cost <= best_cost + 1.0e-6f) ++exact[m];
            if (d <= d0 * 1.05f + 1.0e-6f) ++within[m];
        }
    }
    for (int m = 0; m < 4; ++m)
        printf("%-12s best %u/%u, within 5%% %u/%u\n", names[m], exact[m], kQueries, within[m], kQueries);
    CHECK(exact[2] == kQueries);
    CHECK(exact[3] == kQueries);
    CHECK(within[1] * 100 >= kQueries * 95);
}

}  // namespace

int main()
{
    test_cook_and_register();
    test_features_and_mirror();
    test_search();
    printf("AGES-PASS motion mm database\n");
    return 0;
}
