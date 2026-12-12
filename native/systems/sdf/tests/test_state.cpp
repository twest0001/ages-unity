// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State keeps handles and answers; broken state is refused and leaves nothing.
#include "sdf_test.hpp"

using namespace test;

namespace {

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    std::vector<uint8_t>* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    out->insert(out->end(), bytes, bytes + size);
    return AGES_OK;
}

struct Saved {
    std::vector<uint8_t> blob;
    std::vector<uint8_t> mesh_blob;
    ages_sdf_mesh mesh;
    ages_sdf_scene scene;
    ages_sdf_instance instance;
    float distance;
};

Saved save()
{
    Plugin p;
    Saved s;
    s.scene = scene(p);
    s.mesh_blob = bake(p, box(0.5f));
    const ages_sdf_mesh m = s.mesh = add_mesh(p, s.scene, s.mesh_blob);
    s.instance = add_instance(p, s.scene, instance_desc(m, {1, 2, 3}));
    s.distance = distance(p, s.scene, {1.7f, 2, 3}).distance;
    const ages_writer w = {&s.blob, append};
    CHECK(p.desc->state_save(p.ctx, &w) == AGES_OK);
    return s;
}

// What the host does for a new image before its state moves across.
void register_again(const Plugin& p, const Saved& s)
{
    const ages_cview view = {s.mesh_blob.data(), s.mesh_blob.size(), 1, 0};
    CHECK(p.api->mesh_register(p.ctx, s.mesh, &view) == AGES_OK);
    CHECK(p.api->mesh_register(p.ctx, s.mesh, &view) == AGES_ERR_STATE);
}

}  // namespace

int main()
{
    section("round trip", [] {
        const Saved s = save();
        CHECK(s.blob.size() < s.mesh_blob.size());  // no mesh data in the state
        Plugin p;
        register_again(p, s);
        CHECK(p.desc->state_load(p.ctx, s.blob.data(), s.blob.size()) == AGES_OK);
        const ages_sdf_distance_result r = distance(p, s.scene, {1.7f, 2, 3});
        CHECK(r.instance.id == s.instance.id);
        CHECK(r.distance == s.distance);
        CHECK(p.api->mesh_release(p.ctx, s.mesh) == AGES_ERR_STATE);
        CHECK(p.api->scene_destroy(p.ctx, s.scene) == AGES_OK);
        CHECK(p.api->mesh_release(p.ctx, s.mesh) == AGES_OK);
    });

    section("state without its meshes is refused", [] {
        const Saved s = save();
        Plugin p;
        CHECK(p.desc->state_load(p.ctx, s.blob.data(), s.blob.size()) == AGES_ERR_NOT_FOUND);
        CHECK(p.api->scene_commit(p.ctx, s.scene) == AGES_ERR_INVALID_HANDLE);
        register_again(p, s);
        CHECK(p.desc->state_load(p.ctx, s.blob.data(), s.blob.size()) == AGES_OK);
    });

    section("fuzz: broken state leaves the context empty", [] {
        const Saved s = save();
        uint32_t seed = 7;
        const auto next = [&] { return seed = seed * 1664525u + 1013904223u; };
        for (int round = 0; round < 3000; ++round) {
            std::vector<uint8_t> bad = s.blob;
            const size_t span = (round & 1) ? bad.size() : size_t(256);
            bad[next() % (span < bad.size() ? span : bad.size())] ^= uint8_t(next() >> 8 | 1u);
            if (round % 3 == 0) bad.resize(next() % bad.size() + 1);
            if ((round & 2) && bad.size() >= sizeof(ages_state_header)) {  // repair size and checksum
                const uint64_t total = bad.size();
                memcpy(bad.data() + offsetof(ages_state_header, total_size), &total, sizeof(total));
                const size_t head = sizeof(ages_state_header);
                const uint32_t crc = ages::crc32(bad.data() + head, bad.size() - head);
                memcpy(bad.data() + offsetof(ages_state_header, crc32), &crc, sizeof(crc));
            }
            Plugin p;
            register_again(p, s);
            if (p.desc->state_load(p.ctx, bad.data(), bad.size()) != AGES_OK)
                CHECK(p.api->scene_commit(p.ctx, s.scene) == AGES_ERR_INVALID_HANDLE);
        }
    });
    return done();
}
