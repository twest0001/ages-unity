// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k damaged CLTH and CRBD blobs: rejected or safe to use, never a crash. Run
// under clang ASan/UBSan. Half the mutants get their hashes recomputed so the
// checks behind the hash run too.
#include "cloth_c_common.hpp"
#include "blob_sections.hpp"

using ages::cloth::AssetView;
using ages::cloth::BindingView;
using ages::cloth::BlobHeader;
using ages::cloth::Section;

namespace {

// FNV-1a 64, as the blob writer computes it.
uint64_t fnv(const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

void rehash_asset(test::Bytes& b)
{
    if (b.size() < sizeof(BlobHeader)) return;
    BlobHeader h;
    memcpy(&h, b.data(), sizeof h);
    h.size = b.size();
    h.content_hash = fnv(b.data() + sizeof h, b.size() - sizeof h);
    memcpy(b.data(), &h, sizeof h);
}

void rehash_binding(test::Bytes& b, uint64_t hash_at)
{
    if (b.size() < sizeof(BlobHeader) || hash_at + 8 > b.size()) return;
    memset(&b[hash_at], 0, 8);
    const uint64_t h = fnv(b.data(), b.size());
    memcpy(&b[hash_at], &h, 8);
}

// Reads everything an accepted asset exposes, so a bad count shows under ASan.
void use(const AssetView& a)
{
    for (int32_t l = 0; l < a.lod_count; ++l) {
        const ages::cloth::LodView& lod = a.lods[l];
        std::vector<ages::cloth::SkinMatrix> matrices(size_t(a.bone_names.count));
        std::vector<ages::cloth::Vec3> p(size_t(lod.particle_count)), n(size_t(lod.particle_count));
        ages::cloth::skin_sim_mesh(lod.positions, lod.normals, lod.influences, matrices.data(), a.bone_names.count, 0,
                                   lod.particle_count, p.data(), n.data());
    }
}

void use(const BindingView& b, const AssetView& a)
{
    for (int32_t l = 0; l < b.lod_count; ++l) {
        const BindingView::Lod& lod = b.lods[l];
        if (!lod.render_vertex_count) continue;
        std::vector<ages::cloth::Vec3> sim(size_t(a.lods[l].particle_count));
        std::vector<ages::cloth::Vec3> out(size_t(lod.render_vertex_count));
        ages::cloth::WrapDeformInput in = {};
        in.mapping = lod.mapping;
        in.influence_count = lod.influence_count;
        in.sim_positions = sim.data();
        in.sim_normals = sim.data();
        ages::cloth::wrap_deform(in, 0, lod.render_vertex_count, out.data(), nullptr, nullptr);
    }
}

}  // namespace

int main()
{
    test::section("ages_cloth_fuzz_blobs", [] {
        rig::Cloth cloth;
        const std::vector<rig::Mesh> lods = {rig::grid(9, 9, 0.1f), rig::grid(5, 5, 0.2f)};
        test::Bytes asset, binding;
        CHECK(rig::cook(cloth, lods, nullptr, asset) == AGES_OK);
        const std::vector<ages_vec3> normals = rig::normals_of(lods[0].positions, lods[0].indices);
        CHECK(rig::cook_binding(cloth, asset, lods[0], normals, {}, 0, 0, true, binding) == AGES_OK);
        AssetView good;
        CHECK(ages::cloth::validate_asset(asset.data(), asset.size(), &good) == AGES_OK);
        if (test::g_failures) return;
        const Section* hash = ages::cloth::find_section(reinterpret_cast<const BlobHeader*>(binding.data()),
                                                        AGES_FOURCC('B', 'H', 'S', 'H'), -1);
        CHECK(hash != nullptr);
        if (!hash) return;
        const uint64_t hash_at = hash->offset;

        test::Random rng(3);
        for (uint32_t i = 0; i < 50000; ++i) {
            test::Bytes b = test::mutate(asset, rng);
            if (i & 1) rehash_asset(b);
            AssetView view;
            if (ages::cloth::validate_asset(b.data(), b.size(), &view) == AGES_OK) use(view);

            b = test::mutate(binding, rng);
            if (i & 1) rehash_binding(b, hash_at);
            BindingView bv;
            if (ages::cloth::validate_binding(b.data(), b.size(), good, &bv) == AGES_OK) use(bv, good);
        }
    });
    return test::g_failures ? 1 : 0;
}
