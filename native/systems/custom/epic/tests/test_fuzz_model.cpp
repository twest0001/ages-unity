// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: none; exercises code derived from Engine/Plugins/Mutable (it includes derived headers).
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* model_register is the trust boundary: every damaged blob must be refused or
 * register cleanly and build without crashing. Run under ASan and UBSan. */
#include <string.h>

#include "../../../geom/tests/test_host.hpp"
#include "../../tests/vm_blob.hpp"

using namespace blobtest;

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

std::vector<uint64_t> make_model(uint64_t* size)
{
    Writer w;
    const Address mesh = w.op(OpType::MeshConstant, DataType::Mesh, MeshConstantArgs{w.triangle(1.0f), NO_INDEX});
    const std::vector<SurfaceValueRef> values;
    const Address surface = w.op_list(OpType::SurfaceNew, DataType::Surface,
                                      SurfaceNewArgs{mesh, ages_name_id("skin"), 1, 0, 0}, values);
    const Address lod = w.op_list(OpType::LodNew, DataType::Lod, ListArgs{0, 1}, std::vector<Address>{surface});
    const Address component = w.op_list(OpType::ComponentNew, DataType::Component, ListArgs{ages_name_id("body"), 1},
                                        std::vector<Address>{lod});
    const Address root = w.op_list(OpType::ObjectNew, DataType::Object, ListArgs{0, 1}, std::vector<Address>{component});
    return w.finish(root, 1, size);
}

} // namespace

int main()
{
    TestHost host;
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    CHECK(desc);
    const ages_custom_api* api = static_cast<const ages_custom_api*>(desc->api);
    ages_plugin_ctx* ctx = nullptr;
    CHECK(desc->init(&host.api, &ctx) == AGES_OK);

    uint64_t size = 0;
    const std::vector<uint64_t> good = make_model(&size);
    uint32_t seed = 12345;
    auto random = [&seed]() { return seed = seed * 1664525u + 1013904223u; };
    uint32_t accepted = 0;
    for (uint32_t round = 0; round < 20000; ++round) {
        std::vector<uint64_t> blob = good;
        uint8_t* bytes = reinterpret_cast<uint8_t*>(blob.data());
        const uint32_t edits = 1 + (random() >> 28);
        for (uint32_t i = 0; i < edits; ++i) bytes[(random() >> 8) % size] = uint8_t(random() >> 24);
        const uint64_t length = round % 7 == 0 ? (random() >> 8) % size : size;
        if (api->model_register(ctx, 1, blob.data(), length, 0) != AGES_OK) continue;
        ++accepted;

        ages_custom_instance_desc id = {sizeof(id), AGES_CUSTOM_INSTANCE_DESC_VERSION, 1, 0, 0};
        ages_custom_instance instance;
        if (api->instance_create(ctx, &id, &instance) == AGES_OK) {
            ages_custom_build_desc bd = {sizeof(bd), AGES_CUSTOM_BUILD_DESC_VERSION, 0, 0, 0, 0};
            ages_custom_build build;
            if (api->build_create(ctx, instance, &bd, &build) == AGES_OK) {
                api->build_step(ctx, build, 0, nullptr, nullptr); /* any result, no crash */
                CHECK(api->build_release(ctx, build) == AGES_OK);
            }
            CHECK(api->instance_destroy(ctx, instance) == AGES_OK);
        }
        CHECK(api->model_unregister(ctx, 1) == AGES_OK);
    }
    printf("custom fuzz: %u of 20000 damaged blobs were accepted\n", accepted);
    desc->shutdown(ctx);
    CHECK(host.live.load() == 0);
    return 0;
}
