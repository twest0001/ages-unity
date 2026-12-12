// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The generated HLSL: what each operator emits, that it depends only on the
// topology, and failure of the output. Compiling it is the shader check's job.
#include <string>

#include "ages/materials/ir.hpp"
#include "materials_test.hpp"

using test::Fixture;

namespace {

std::string text_of(Fixture& fx, ages_mat_instance i)
{
    const uint64_t hash = fx.compiled(i).topology_hash;
    uint64_t size = 0;
    CHECK(fx.api->topology_hlsl(fx.ctx, hash, nullptr, 0, &size) == AGES_OK);
    std::string out(size_t(size), '\0');
    if (size) CHECK(fx.api->topology_hlsl(fx.ctx, hash, &out[0], size, &size) == AGES_OK);
    if (!out.empty()) out.pop_back();  // the NUL
    return out;
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

}  // namespace

int main()
{
    test::section("vertical and blend text", [] {
        Fixture fx;
        ages_mat_instance paint = {}, rusted = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, nullptr, &paint) == AGES_OK);
        CHECK(fx.api->instance_create(fx.ctx, test::kRusted, nullptr, &rusted) == AGES_OK);

        const std::string a = text_of(fx, paint);
        CHECK(has(a, "#define AGES_MAT_CLOSURES 2\n"));
        CHECK(has(a, "#define AGES_MAT_TEXTURES 1\n"));
        CHECK(has(a, "#include \"ages_mat_surface.hlsl\""));
        CHECK(has(a, "AgesMatLoadLayer(base + 2u)"));
        CHECK(has(a, "AgesMatLoadLayer(base + 11u)"));
        CHECK(has(a, "AgesMatApplyMetalness(s0);"));
        CHECK(has(a, "AGES_MAT_SAMPLE(0, uv0_0).rgb"));
        CHECK(has(a, "AgesMatLayerTransmittance(s1, IN)"));
        CHECK(has(a, "S.closureCount = 2u;"));

        const std::string b = text_of(fx, rusted);
        CHECK(has(b, "#define AGES_MAT_CLOSURES 1\n"));
        CHECK(has(b, "#define AGES_MAT_TEXTURES 2\n"));
        // The blend's numbers follow the two slabs.
        CHECK(has(b, "AGES_MAT_PARAM(base + 20u))"));
        CHECK(has(b, "AgesMatCoverageNormalMix(w0, w1, m0)"));
        CHECK(has(b, "s0.roughness = lerp(s0.roughness, s1.roughness, x0);"));
        CHECK(has(b, "S.closureCount = 1u;"));
    });

    test::section("a folded clear coat", [] {
        Fixture fx;
        ages_mat_compile_options o = {sizeof(o), AGES_MAT_COMPILE_OPTIONS_VERSION, 1, AGES_MAT_LAYER_ALL};
        ages_mat_instance i = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kPaint, &o, &i) == AGES_OK);
        const std::string text = text_of(fx, i);
        CHECK(has(text, "#define AGES_MAT_CLOSURES 1\n"));
        CHECK(has(text, "w0 = AgesMatCoatBlend(s0, s1, w0, m0 * w1, IN);"));
    });

    test::section("numbers and texture ids do not change the text", [] {
        Fixture fx;
        ages_mat_instance i = {};
        CHECK(fx.api->instance_create(fx.ctx, test::kRusted, nullptr, &i) == AGES_OK);
        const std::string before = text_of(fx, i);
        const ages_mat_param p = Fixture::attr(0x02, AGES_MAT_ATTR_ROUGHNESS, 0.9f);
        CHECK(fx.api->instance_set_params(fx.ctx, i, &p, 1) == AGES_OK);
        const ages_mat_texture_override t = {test::kTexMask, 900};
        CHECK(fx.api->instance_set_textures(fx.ctx, i, &t, 1) == AGES_OK);
        CHECK(text_of(fx, i) == before);
    });

    test::section("output failure", [] {
        ages::materials::Ir ir = {};
        ir.slab_count = ir.inst_count = ir.closure_count = 1;
        for (auto& s : ir.slabs[0].tex) s.slot = -1;
        ages::materials::TextOut out = {nullptr, [](void*, const char*, uint32_t) { return false; }};
        CHECK(ages::materials::ir_emit_hlsl(ir, 1, out) == AGES_ERR_OUT_OF_MEMORY);
        ir.closure_count = 2;  // does not match the program
        out.append = [](void*, const char*, uint32_t) { return true; };
        CHECK(ages::materials::ir_emit_hlsl(ir, 1, out) == AGES_ERR_INVALID_ARG);
    });

    return test::done();
}
