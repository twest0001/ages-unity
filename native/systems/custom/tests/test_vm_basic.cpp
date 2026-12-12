// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: none; exercises code derived from Engine/Plugins/Mutable (it includes derived headers).
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Loader, parameters, switching, budgeted stepping, state and corrupt input,
 * through the public table. */
#include "../../geom/tests/test_host.hpp"
#include "vm_blob.hpp"

using namespace blobtest;

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

/* One component, one LOD, one surface. The mesh is a small or a large triangle
 * by the bool parameter "big"; the surface carries the scalar parameter "glow". */
std::vector<uint64_t> make_model(uint64_t* size)
{
    Writer w;
    const uint32_t big = w.param("big", AGES_CUSTOM_PARAM_BOOL, 0.0f, 0);
    const uint32_t glow = w.param("glow", AGES_CUSTOM_PARAM_SCALAR, 0.25f);

    const Address selector = w.op(OpType::BoolParameter, DataType::Bool, ParameterArgs{big});
    const Address small_mesh = w.op(OpType::MeshConstant, DataType::Mesh, MeshConstantArgs{w.triangle(1.0f), NO_INDEX});
    const Address big_mesh = w.op(OpType::MeshConstant, DataType::Mesh, MeshConstantArgs{w.triangle(2.0f), NO_INDEX});
    const Address mesh = w.op(OpType::Conditional, DataType::Mesh, ConditionalArgs{selector, big_mesh, small_mesh});
    const Address value = w.op(OpType::ScalarParameter, DataType::Scalar, ParameterArgs{glow});

    const std::vector<SurfaceValueRef> values = {{ages_name_id("_Glow"), AGES_CUSTOM_VALUE_SCALAR, value}};
    const Address surface = w.op_list(OpType::SurfaceNew, DataType::Surface,
                                      SurfaceNewArgs{mesh, ages_name_id("skin"), 42, 0, 1}, values);
    const Address lod = w.op_list(OpType::LodNew, DataType::Lod, ListArgs{0, 1}, std::vector<Address>{surface});
    const Address component = w.op_list(OpType::ComponentNew, DataType::Component, ListArgs{ages_name_id("body"), 1},
                                        std::vector<Address>{lod});
    const Address root = w.op_list(OpType::ObjectNew, DataType::Object, ListArgs{0, 1}, std::vector<Address>{component});
    return w.finish(root, 1, size);
}

struct Rig {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_custom_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    Rig()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_custom_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Rig()
    {
        desc->shutdown(ctx);
        CHECK(host.live.load() == 0);
    }
};

/* Builds the instance and returns the x of vertex 1 and the glow value. */
void build(Rig& r, ages_custom_instance instance, uint64_t budget_ns, float* x, float* glow)
{
    ages_custom_build_desc desc = {sizeof(desc), AGES_CUSTOM_BUILD_DESC_VERSION, 0, 0, 0, 0};
    ages_custom_build handle;
    CHECK(r.api->build_create(r.ctx, instance, &desc, &handle) == AGES_OK);
    ages_result result;
    int steps = 0;
    do {
        result = r.api->build_step(r.ctx, handle, budget_ns, nullptr, nullptr);
        CHECK(++steps < 10000);
    } while (result == AGES_CUSTOM_PENDING);
    CHECK(result == AGES_OK);

    ages_custom_lod_info lod = {};
    lod.size = sizeof(lod);
    lod.version = AGES_CUSTOM_LOD_INFO_VERSION;
    CHECK(r.api->lod_info(r.ctx, handle, 0, 0, &lod) == AGES_OK);
    CHECK(lod.vertex_count == 3 && lod.index_count == 3 && lod.surface_count == 1);

    ages_vec3 positions[3];
    uint32_t indices[3];
    ages_custom_mesh_out out = {};
    out.size = sizeof(out);
    out.version = AGES_CUSTOM_MESH_OUT_VERSION;
    out.positions = {positions, 3, sizeof(ages_vec3), 0};
    out.indices = {indices, 3, sizeof(uint32_t), 0};
    CHECK(r.api->mesh_copy(r.ctx, handle, 0, 0, &out) == AGES_OK);
    *x = positions[1].x;

    ages_custom_surface_info surface = {};
    surface.size = sizeof(surface);
    surface.version = AGES_CUSTOM_SURFACE_INFO_VERSION;
    CHECK(r.api->surface_info(r.ctx, handle, 0, 0, 0, &surface) == AGES_OK);
    CHECK(surface.material_ref == 42 && surface.value_count == 1);
    ages_custom_surface_value value;
    const ages_view view = {&value, 1, sizeof(value), 0};
    CHECK(r.api->surface_values_copy(r.ctx, handle, 0, 0, 0, &view) == AGES_OK);
    *glow = value.f[0];
    CHECK(r.api->build_release(r.ctx, handle) == AGES_OK);
    CHECK(r.api->build_release(r.ctx, handle) == AGES_ERR_INVALID_HANDLE);
}

ages_result AGES_CALL append(void* user, const void* data, uint64_t size)
{
    auto* out = static_cast<std::vector<uint8_t>*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}

void test_values_and_state()
{
    uint64_t size = 0;
    const std::vector<uint64_t> blob = make_model(&size);
    std::vector<uint8_t> saved;
    ages_custom_instance instance;
    {
        Rig r;
        CHECK(r.api->model_register(r.ctx, 7, blob.data(), size, AGES_ASSET_REG_COPY) == AGES_OK);
        ages_custom_instance_desc desc = {sizeof(desc), AGES_CUSTOM_INSTANCE_DESC_VERSION, 7, 0, 0};
        CHECK(r.api->instance_create(r.ctx, &desc, &instance) == AGES_OK);
        CHECK(r.api->model_unregister(r.ctx, 7) == AGES_ERR_STATE);

        float x = 0, glow = 0;
        build(r, instance, 0, &x, &glow);
        CHECK(x == 1.0f && glow == 0.25f);

        ages_custom_value v = {};
        v.type = AGES_CUSTOM_PARAM_BOOL;
        v.i = 1;
        CHECK(r.api->param_set(r.ctx, instance, 0, &v) == AGES_OK);
        CHECK(r.api->param_set(r.ctx, instance, 1, &v) == AGES_ERR_INVALID_ARG); /* wrong type */
        build(r, instance, 0, &x, &glow);
        CHECK(x == 2.0f);
        build(r, instance, 1, &x, &glow); /* about one op per step */
        CHECK(x == 2.0f && glow == 0.25f);

        const ages_writer writer = {&saved, append};
        CHECK(r.desc->state_save(r.ctx, &writer) == AGES_OK);
    }
    {
        Rig r;
        CHECK(r.api->model_register(r.ctx, 7, blob.data(), size, AGES_ASSET_REG_RETAIN) == AGES_OK);
        CHECK(r.desc->state_load(r.ctx, saved.data(), saved.size()) == AGES_OK);
        float x = 0, glow = 0;
        build(r, instance, 0, &x, &glow); /* the old handle still works */
        CHECK(x == 2.0f);
        CHECK(r.desc->state_load(r.ctx, saved.data(), saved.size() / 2) != AGES_OK);
    }
}

void test_corrupt()
{
    uint64_t size = 0;
    const std::vector<uint64_t> blob = make_model(&size);
    Rig r;
    r.host.quiet = true;
    for (uint64_t cut = 0; cut < size; cut += 7)
        CHECK(r.api->model_register(r.ctx, 1, blob.data(), cut, AGES_ASSET_REG_COPY) != AGES_OK);
    /* Any flipped byte after the header breaks the hash; header bytes are checked. */
    for (uint64_t at = 0; at < 24; ++at) {
        std::vector<uint64_t> bad = blob;
        reinterpret_cast<uint8_t*>(bad.data())[at] ^= 0x40;
        CHECK(r.api->model_register(r.ctx, 1, bad.data(), size, AGES_ASSET_REG_COPY) != AGES_OK);
    }
}

} // namespace

int main()
{
    test_values_and_state();
    test_corrupt();
    std::printf("AGES-PASS custom vm basic\n");
    return 0;
}
