// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A few maths nodes, each evaluated through a compiled graph that stores the
// result in a variable. Not every node: extend the tables as they are checked.
#include <math.h>
#include "rigvm_test.hpp"

using namespace rv_test;

namespace {

// Runs event.solve -> var.set(out = node) and returns the variable's words.
ages_rigvm_value evaluate(Lib& lib, ages_asset_id id, Graph g, uint32_t node, uint32_t output, int32_t type)
{
    g.variables.push_back({"out", type, AGES_RIGVM_VARIABLE_PUBLIC, {}});
    const uint32_t solve = g.node("event.solve");
    const uint32_t set = g.node("var.set", type, 0);
    g.link(solve, 0, set, 0);
    g.link(node, output, set, 1);
    Blob program;
    CHECK(g.compile(lib, program) == AGES_OK);
    lib.add(id, program);
    const ages_rigvm_instance inst = lib.instance(id);
    std::vector<ages_transform> out;
    CHECK(lib.run(inst, rest_pose(1), out) == AGES_OK);
    ages_rigvm_value v = {};
    v.inst = inst;
    v.name_id = ages_name_id("out");
    CHECK(lib.api->get_variables(lib.ctx, &v, 1) == AGES_OK);
    CHECK(v.type == type);
    CHECK(lib.api->instance_destroy(lib.ctx, inst) == AGES_OK);
    return v;
}

struct FloatCase {
    const char* node;
    uint32_t count;
    float in[3];
    float expected;
};

struct IntCase {
    const char* node;
    int32_t a, b, expected;
};

}  // namespace

int main()
{
    Lib lib;
    Blob h;
    lib.chain(1, h);
    lib.add(kHierarchy, h);
    ages_asset_id next = 10;

    const FloatCase floats[] = {
        {"math.float.add", 2, {2, 3}, 5},         {"math.float.sub", 2, {2, 3}, -1},
        {"math.float.mul", 2, {2, 3}, 6},         {"math.float.div", 2, {6, 3}, 2},
        {"math.float.div", 2, {6, 0}, 0},         {"math.float.min", 2, {2, 3}, 2},
        {"math.float.max", 2, {2, 3}, 3},         {"math.float.clamp", 3, {5, 0, 1}, 1},
        {"math.float.lerp", 3, {2, 4, 0.5f}, 3},
    };
    for (const FloatCase& c : floats) {
        Graph g;
        const uint32_t n = g.node(c.node);
        for (uint32_t i = 0; i < c.count; ++i) g.set(n, i, AGES_RIGVM_TYPE_FLOAT, &c.in[i], 4);
        const ages_rigvm_value v = evaluate(lib, next++, g, n, c.count, AGES_RIGVM_TYPE_FLOAT);
        float result;
        memcpy(&result, v.value, 4);
        CHECK_NEAR(result, c.expected, 1e-6f);
    }

    const IntCase ints[] = {
        {"math.int.add", 2, 3, 5}, {"math.int.sub", 2, 3, -1}, {"math.int.mul", 2, 3, 6},
        {"math.int.div", 7, 2, 3}, {"math.int.div", 7, 0, 0},
    };
    for (const IntCase& c : ints) {
        Graph g;
        const uint32_t n = g.node(c.node);
        g.set_int(n, 0, c.a);
        g.set_int(n, 1, c.b);
        const ages_rigvm_value v = evaluate(lib, next++, g, n, 2, AGES_RIGVM_TYPE_INT);
        CHECK(static_cast<int32_t>(v.value[0]) == c.expected);
    }

    {
        Graph g;
        const uint32_t n = g.node("math.vec3.dot");
        const float a[3] = {1, 2, 3}, b[3] = {4, 5, 6};
        g.set(n, 0, AGES_RIGVM_TYPE_VEC3, a, sizeof a);
        g.set(n, 1, AGES_RIGVM_TYPE_VEC3, b, sizeof b);
        const ages_rigvm_value v = evaluate(lib, next++, g, n, 2, AGES_RIGVM_TYPE_FLOAT);
        float result;
        memcpy(&result, v.value, 4);
        CHECK_NEAR(result, 32.0f, 1e-5f);
    }
    return 0;
}
