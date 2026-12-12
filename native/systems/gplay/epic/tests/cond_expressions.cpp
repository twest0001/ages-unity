// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WorldConditions/Source/WorldConditionsTestSuite/Private/WorldConditionsTest.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// The original test condition compares a context integer with a constant: here,
// a COMPARE condition on an I32 slot.

#include "../../tests/gplay_test.hpp"

using namespace gptest;

namespace {

// System.AI.WorldConditions.Eval and .EvalInvert
void eval_and_invert()
{
    Library lib;
    lib.create_world();
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    b.equals(v, 0).invert = 1;
    CHECK(lib.add(1, b.build()) == AGES_OK);
    const ages_gplay_cond_state s = lib.state(1);
    CHECK(lib.write(s, v, i32(1)) == AGES_OK);
    CHECK(lib.api->cond_activate(lib.ctx, lib.world, s) == AGES_OK);
    CHECK(lib.eval(s));
}

// System.AI.WorldConditions.CachedEval: the cached result changes only when the
// persistent value is written.
void cached_eval()
{
    Library lib;
    lib.create_world();
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    b.equals(v, 1);
    CHECK(lib.add(1, b.build()) == AGES_OK);
    const ages_gplay_cond_state s = lib.state(1);
    CHECK(lib.write(s, v, i32(1)) == AGES_OK);
    CHECK(lib.api->cond_activate(lib.ctx, lib.world, s) == AGES_OK);
    CHECK(lib.eval(s));
    CHECK(lib.eval(s));
    CHECK(lib.write(s, v, i32(0)) == AGES_OK);
    CHECK(!lib.eval(s));
    CHECK(lib.api->cond_deactivate(lib.ctx, lib.world, s) == AGES_OK);
    CHECK(!lib.eval(s));
}

// System.AI.WorldConditions.EvalComplex: (A || B) && ((C && D) || E)
void eval_complex()
{
    Library lib;
    lib.create_world();
    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_DYNAMIC);
    b.equals(v, 0);
    b.equals(v, 1, AGES_GPLAY_COND_OP_OR, 1);
    b.equals(v, 1, AGES_GPLAY_COND_OP_AND, 0);
    b.equals(v, 1, AGES_GPLAY_COND_OP_AND, 2);
    b.equals(v, 0, AGES_GPLAY_COND_OP_OR, 1);
    CHECK(lib.add(1, b.build()) == AGES_OK);
    const ages_gplay_cond_state s = lib.state(1);
    CHECK(lib.api->cond_activate(lib.ctx, lib.world, s) == AGES_OK);
    ages_gplay_value value = i32(1);
    CHECK(lib.eval(s, &value, 1));
    value = i32(0);
    CHECK(lib.eval(s, &value, 1));
    value = i32(2);
    CHECK(!lib.eval(s, &value, 1));

    char text[256];
    uint32_t length = 0;
    CHECK(lib.api->cond_describe(lib.ctx, 1, text, sizeof(text), &length) == AGES_OK);
    CHECK(strcmp(text, "IF ([v == 0] OR [v == 1]) AND (([v == 1] AND [v == 1]) OR [v == 0])") == 0);
}

// System.AI.WorldConditions.Empty and .FailingActivate
void empty_and_failing_activate()
{
    Library lib;
    lib.create_world();
    CondBuilder empty;
    CHECK(lib.add(1, empty.build()) == AGES_OK);
    CHECK(lib.eval(lib.state(1)));  // true without activation

    CondBuilder b;
    const uint32_t v = b.slot("v", AGES_GPLAY_VALUE_I32, AGES_GPLAY_COND_SLOT_PERSISTENT);
    b.equals(v, 1);
    CHECK(lib.add(2, b.build()) == AGES_OK);
    const ages_gplay_cond_state s = lib.state(2);
    CHECK(lib.api->cond_activate(lib.ctx, lib.world, s) == AGES_ERR_STATE);
    CHECK(!lib.eval(s));
}

}  // namespace

int main()
{
    eval_and_invert();
    cached_eval();
    eval_complex();
    empty_and_failing_activate();
    printf("AGES-PASS GP-A-3 condition expressions\n");
    return 0;
}
