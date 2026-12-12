// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Calc programs: every opcode, the verifier (checked against an exhaustive walk
// of random programs) and native programs.
#include <set>
#include <utility>

#include "src/runtime.hpp"
#include "systems/ability/tests/ab_support.hpp"

using namespace abt;
using Code = std::vector<ages_ab_calc_instr>;

namespace {

struct Vm : Plugin {
    ages::ab::World* w = nullptr;
    std::vector<float> captures = {3.0f, 4.0f};
    ages_ab_effect_spec spec = {};
    std::vector<uint32_t> source_tags = {10, 20}, target_tags = {30}, spec_tags = {40};

    Vm()
    {
        add(curves(7, id("Row"), {{0, 0, 2, 2}, {10, 20, 2, 2}}));
        CHECK(link() == AGES_OK);
        create_world();
        w = ages::ab::world_from(ctx, world);
        spec.sbc_count = 1;
        spec.sbc_tags[0] = 99;
        spec.sbc_values[0] = 2.5f;
    }
    ages::ab::CalcInput input()
    {
        ages::ab::CalcInput in = {};
        in.world = w;
        in.captures = captures.data();
        in.capture_count = uint32_t(captures.size());
        in.spec = &spec;
        in.level = 5.0f;
        in.stacks = 2.0f;
        in.ability_level = 6.0f;
        in.meta = 7.0f;
        in.duration = 8.0f;
        in.period = 0.5f;
        in.source_tags = {source_tags.data(), uint32_t(source_tags.size())};
        in.target_tags = {target_tags.data(), uint32_t(target_tags.size())};
        in.spec_tags = {spec_tags.data(), uint32_t(spec_tags.size())};
        return in;
    }
    ages_ab_calc_result run_blob(Bytes& blob, bool expect = true)
    {
        ages::ab::Asset a;
        a.blob = blob.data();
        a.size = blob.size();
        a.id = 50;
        ages_ab_calc_result r = {};
        CHECK(ages::ab::calc_run(a, input(), &r) == expect);
        return r;
    }
    ages_ab_calc_result run(Code code)
    {
        code.push_back(op(AGES_AB_OP_RETURN));
        const std::vector<ages_ab_calc_capture> caps = {{id("A"), 0, 0, 0}, {id("B"), 1, 0, 0}};
        Bytes blob = calc(50, AGES_AB_CALC_MAGNITUDE, caps, code);
        CHECK(ages::ab::calc_validate(ages::Host(test::host()), blob.data(), blob.size()) == AGES_OK);
        return run_blob(blob);
    }
    float value(const Code& code) { return run(code).value; }
};

void inputs()
{
    Vm v;
    CHECK(v.value({push(1.5f)}) == 1.5f);
    CHECK(v.value({op(AGES_AB_OP_CAPTURE, 0, 0)}) == 3.0f);
    CHECK(v.value({op(AGES_AB_OP_CAPTURE, 0, 1)}) == 4.0f);
    CHECK(v.value({op(AGES_AB_OP_SBC, 99)}) == 2.5f);
    CHECK(v.value({op(AGES_AB_OP_SBC, 98)}) == 0.0f);
    const float slots[] = {5.0f, 2.0f, 6.0f, 7.0f, 8.0f, 0.5f};
    for (uint8_t s = 0; s < 6; ++s) CHECK(v.value({op(AGES_AB_OP_INPUT, 0, s)}) == slots[s]);
    CHECK(near(v.value({push(4.0f), op(AGES_AB_OP_CURVE, id("Row"))}), 8.0f));
    CHECK(v.value({op(AGES_AB_OP_HAS_TAG, 20, AGES_AB_TAGS_OF_SOURCE)}) == 1.0f);
    CHECK(v.value({op(AGES_AB_OP_HAS_TAG, 30, AGES_AB_TAGS_OF_SOURCE)}) == 0.0f);
    CHECK(v.value({op(AGES_AB_OP_HAS_TAG, 30, AGES_AB_TAGS_OF_TARGET)}) == 1.0f);
    CHECK(v.value({op(AGES_AB_OP_HAS_TAG, 40, AGES_AB_TAGS_OF_SPEC)}) == 1.0f);
}

void operators()
{
    Vm v;
    const auto two = [&](uint8_t code, float a, float b) { return v.value({push(a), push(b), op(code)}); };
    const auto one = [&](uint8_t code, float a) { return v.value({push(a), op(code)}); };
    CHECK(two(AGES_AB_OP_ADD, 7, 2) == 9 && two(AGES_AB_OP_SUB, 7, 2) == 5);
    CHECK(two(AGES_AB_OP_MUL, 7, 2) == 14 && two(AGES_AB_OP_DIV, 7, 2) == 3.5f);
    CHECK(two(AGES_AB_OP_DIV, 7, 0) == 0 && two(AGES_AB_OP_DIV, 7, 1e-9f) == 0);
    CHECK(two(AGES_AB_OP_MIN, 7, 2) == 2 && two(AGES_AB_OP_MAX, 7, 2) == 7);
    CHECK(two(AGES_AB_OP_LT, 1, 2) == 1 && two(AGES_AB_OP_LT, 2, 2) == 0);
    CHECK(two(AGES_AB_OP_LE, 2, 2) == 1 && two(AGES_AB_OP_GT, 2, 1) == 1);
    CHECK(two(AGES_AB_OP_GE, 2, 2) == 1 && two(AGES_AB_OP_EQ, 2, 2) == 1);
    CHECK(two(AGES_AB_OP_NE, 2, 2) == 0 && two(AGES_AB_OP_AND, 1, 0) == 0);
    CHECK(two(AGES_AB_OP_AND, 2, 3) == 1 && two(AGES_AB_OP_OR, 0, 3) == 1);
    CHECK(two(AGES_AB_OP_OR, 0, 0) == 0);
    CHECK(one(AGES_AB_OP_NEG, 2) == -2 && one(AGES_AB_OP_ABS, -2) == 2);
    CHECK(one(AGES_AB_OP_FLOOR, -1.5f) == -2 && one(AGES_AB_OP_CEIL, -1.5f) == -1);
    CHECK(one(AGES_AB_OP_ROUND, 2.5f) == 3 && one(AGES_AB_OP_ROUND, -2.5f) == -3);
    CHECK(one(AGES_AB_OP_ROUND, 2.49f) == 2);
    CHECK(one(AGES_AB_OP_SQRT, 9) == 3 && one(AGES_AB_OP_SQRT, -9) == 0);
    CHECK(one(AGES_AB_OP_NOT, 0) == 1 && one(AGES_AB_OP_NOT, 5) == 0);
    CHECK(v.value({push(3), op(AGES_AB_OP_POWI, 0, 0, 4)}) == 81);
    CHECK(v.value({push(2), op(AGES_AB_OP_POWI, 0, 0, uint16_t(-2))}) == 0.25f);
    CHECK(v.value({push(0), op(AGES_AB_OP_POWI, 0, 0, uint16_t(-1))}) == 0);
    CHECK(v.value({push(7), op(AGES_AB_OP_POWI, 0, 0, 0)}) == 1);
    CHECK(v.value({push(9), push(0), push(5), op(AGES_AB_OP_CLAMP)}) == 5);
    CHECK(v.value({push(-9), push(0), push(5), op(AGES_AB_OP_CLAMP)}) == 0);
    CHECK(v.value({push(2), push(6), push(0.25f), op(AGES_AB_OP_LERP)}) == 3);
    CHECK(v.value({push(1), push(10), push(20), op(AGES_AB_OP_SELECT)}) == 10);
    CHECK(v.value({push(0), push(10), push(20), op(AGES_AB_OP_SELECT)}) == 20);
    CHECK(v.value({push(3), op(AGES_AB_OP_DUP), op(AGES_AB_OP_MUL)}) == 9);
    CHECK(v.value({push(10), push(4), op(AGES_AB_OP_SWAP), op(AGES_AB_OP_SUB)}) == -6);
    CHECK(v.value({push(1), push(2), op(AGES_AB_OP_POP), op(AGES_AB_OP_NOP)}) == 1);
    // JZ taken and not taken, JMP.
    const auto branch = [&](float condition) {
        return v.value({push(condition), op(AGES_AB_OP_JZ, 0, 0, 2), push(11), op(AGES_AB_OP_JMP, 0, 0, 1), push(22)});
    };
    CHECK(branch(1) == 11 && branch(0) == 22);
    // Nothing non-finite escapes.
    CHECK(v.value({push(__builtin_inff())}) == 0);
    CHECK(two(AGES_AB_OP_MUL, 1e30f, 1e30f) == 0);
    // Falling off the end returns 0.
    Bytes blob = calc(50, AGES_AB_CALC_MAGNITUDE, {}, {push(4)});
    CHECK(v.run_blob(blob).value == 0);
}

void out_mods_and_random()
{
    Vm v;
    Code code;
    for (int i = 0; i < 10; ++i) {
        code.push_back(push(float(i)));
        code.push_back(op(AGES_AB_OP_OUT_MOD, id("Health"), 0));  // add to base
    }
    code.push_back(push(0));
    const ages_ab_calc_result r = v.run(code);
    CHECK(r.mod_count == AGES_AB_CALC_MAX_OUT_MODS);  // further lines are dropped
    CHECK(r.mods[7].magnitude == 7 && r.mods[7].attribute == id("Health"));

    Code random = {op(AGES_AB_OP_INPUT, 0, AGES_AB_IN_RANDOM), op(AGES_AB_OP_RETURN)};
    Bytes blob = calc(50, AGES_AB_CALC_MAGNITUDE, {}, random);
    CHECK(ages::ab::calc_needs_main(blob.data()));
    CHECK(!ages::ab::calc_needs_main(calc(50, 0, {}, {push(1), op(AGES_AB_OP_RETURN)}).data()));
    Vm same;
    for (int i = 0; i < 8; ++i) {
        const float x = v.run_blob(blob).value;
        CHECK(x >= 0 && x < 1 && x == same.run_blob(blob).value);
    }
}

bool accepted(const Bytes& b) { return ages::ab::calc_validate(ages::Host(test::host()), b.data(), b.size()) == AGES_OK; }
bool accepted(const Code& code) { return accepted(calc(50, AGES_AB_CALC_MAGNITUDE, {{id("A"), 0, 0, 0}}, code)); }

void verifier_cases()
{
    CHECK(accepted(Code{}));
    CHECK(!accepted(Code{op(AGES_AB_OP_ADD)}));                 // underflow
    CHECK(!accepted(Code{push(1), op(AGES_AB_OP_ADD)}));
    CHECK(accepted(Code(AGES_AB_CALC_MAX_STACK, push(1))));
    CHECK(!accepted(Code(AGES_AB_CALC_MAX_STACK + 1, push(1))));  // overflow
    Code dup(AGES_AB_CALC_MAX_STACK, push(1));
    dup.push_back(op(AGES_AB_OP_DUP));
    CHECK(!accepted(dup));
    CHECK(!accepted(Code{op(200)}));                            // unknown opcode
    CHECK(!accepted(Code{op(AGES_AB_OP_CAPTURE, 0, 1)}));       // capture out of range
    CHECK(!accepted(Code{op(AGES_AB_OP_INPUT, 0, 7)}));
    CHECK(!accepted(Code{op(AGES_AB_OP_HAS_TAG, 1, 3)}));
    CHECK(!accepted(Code{push(1), op(AGES_AB_OP_OUT_MOD, 0, 0)}));
    CHECK(!accepted(Code{push(1), op(AGES_AB_OP_OUT_MOD, 5, 6)}));
    CHECK(accepted(Code{op(AGES_AB_OP_JMP, 0, 0, 0)}));
    CHECK(!accepted(Code{op(AGES_AB_OP_JMP, 0, 0, 1)}));        // past the end
    // Offsets are unsigned, so there is no encoding of a backward jump: the bit
    // pattern of -2 is a jump far past the end.
    CHECK(!accepted(Code{op(AGES_AB_OP_NOP), op(AGES_AB_OP_JMP, 0, 0, uint16_t(-2))}));
    // One arm leaves a value the other does not: the merge underflows on one path.
    CHECK(!accepted(Code{push(0), op(AGES_AB_OP_JZ, 0, 0, 1), push(1), op(AGES_AB_OP_POP)}));
    CHECK(!accepted(Code(AGES_AB_CALC_MAX_CODE + 1, op(AGES_AB_OP_NOP))));
    CHECK(!accepted(calc(50, 4, {}, {})));                      // purpose
    CHECK(!accepted(calc(50, 0, {}, {push(1)}, AGES_AB_CALC_NATIVE)));
    CHECK(accepted(calc(50, 0, {}, {}, AGES_AB_CALC_NATIVE)));
    CHECK(!accepted(calc(50, 0, {{id("A"), 2, 0, 0}}, {})));    // capture source
    Bytes cut = calc(50, 0, {}, {push(1)});
    cut.resize(cut.size() - 4);
    CHECK(!accepted(cut));
}

// Every reachable (instruction, depth) state of a program: true if none pops an
// empty stack, exceeds the maximum or jumps past the end.
bool walk_is_safe(const Code& code)
{
    std::set<std::pair<size_t, int>> seen;
    std::vector<std::pair<size_t, int>> todo = {{0, 0}};
    while (!todo.empty()) {
        const auto [pc, depth] = todo.back();
        todo.pop_back();
        if (pc == code.size() || !seen.insert({pc, depth}).second) continue;
        const ages_ab_calc_instr& i = code[pc];
        int pops = 0, pushes = 0;
        switch (i.op) {
        case AGES_AB_OP_PUSH: pushes = 1; break;
        case AGES_AB_OP_ADD: pops = 2, pushes = 1; break;
        case AGES_AB_OP_NEG: pops = 1, pushes = 1; break;
        case AGES_AB_OP_CLAMP: pops = 3, pushes = 1; break;
        case AGES_AB_OP_DUP: pops = 1, pushes = 2; break;
        case AGES_AB_OP_SWAP: pops = 2, pushes = 2; break;
        case AGES_AB_OP_POP:
        case AGES_AB_OP_JZ:
        case AGES_AB_OP_RETURN: pops = 1; break;
        default: break;
        }
        if (depth < pops || depth - pops + pushes > int(AGES_AB_CALC_MAX_STACK)) return false;
        const int after = depth - pops + pushes;
        if (i.op == AGES_AB_OP_RETURN) continue;
        if (i.op == AGES_AB_OP_JZ || i.op == AGES_AB_OP_JMP) {
            const size_t to = pc + 1 + i.b;
            if (to > code.size()) return false;
            todo.push_back({to, after});
            if (i.op == AGES_AB_OP_JMP) continue;
        }
        todo.push_back({pc + 1, after});
    }
    return true;
}

// A jump past the end is rejected even where it cannot be reached.
bool jumps_in_range(const Code& code)
{
    for (size_t pc = 0; pc < code.size(); ++pc)
        if ((code[pc].op == AGES_AB_OP_JZ || code[pc].op == AGES_AB_OP_JMP) && pc + 1 + code[pc].b > code.size())
            return false;
    return true;
}

void verifier_random()
{
    // Weighted towards pushes so that deep stacks occur.
    const uint8_t ops[] = {AGES_AB_OP_PUSH, AGES_AB_OP_PUSH, AGES_AB_OP_PUSH, AGES_AB_OP_PUSH, AGES_AB_OP_DUP,
                           AGES_AB_OP_DUP,  AGES_AB_OP_ADD,  AGES_AB_OP_NEG,  AGES_AB_OP_CLAMP, AGES_AB_OP_SWAP,
                           AGES_AB_OP_POP,  AGES_AB_OP_JZ,   AGES_AB_OP_JMP,  AGES_AB_OP_RETURN, AGES_AB_OP_NOP};
    Vm v;
    ages::Rng rng(1234);
    int safe = 0, unsafe = 0, deepest = 0;
    for (int n = 0; n < 40000; ++n) {
        Code code(rng.next() % 48);
        const bool pushy = n & 1;
        for (ages_ab_calc_instr& i : code) {
            i = op(ops[rng.next() % (pushy ? 6 : sizeof ops)]);
            if (i.op == AGES_AB_OP_JZ || i.op == AGES_AB_OP_JMP) i.b = uint16_t(rng.next() % 8);
        }
        const bool expected = walk_is_safe(code) && jumps_in_range(code);
        Bytes blob = calc(50, AGES_AB_CALC_MAGNITUDE, {}, code);
        CHECK(accepted(blob) == expected);
        if (expected) {
            v.run_blob(blob);
            ++safe;
            deepest = code.size() > size_t(deepest) ? int(code.size()) : deepest;
        } else {
            ++unsafe;
        }
        if (test::g_failures) return;
    }
    CHECK(safe > 1000 && unsafe > 1000 && deepest > 20);
}

ages_result AGES_CALL doubled(void* user, const ages_ab_calc_args* args, ages_ab_calc_result* out)
{
    ++*static_cast<int*>(user);
    out->value = args->captures[0] * 2.0f + args->level;
    return AGES_OK;
}

void native()
{
    Vm v;
    Bytes blob = calc(50, AGES_AB_CALC_MAGNITUDE, {{id("A"), 0, 0, 0}}, {}, AGES_AB_CALC_NATIVE);
    v.add(blob);
    CHECK(v.link() == AGES_OK);
    CHECK(ages::ab::calc_needs_main(blob.data()));
    test::g_quiet = true;
    v.run_blob(blob, false);  // nothing bound yet
    test::g_quiet = false;
    int calls = 0;
    CHECK(v.api->calc_bind_native(v.ctx, 50, doubled, &calls) == AGES_OK);
    CHECK(v.run_blob(blob).value == 11.0f);
    v.w->in_range = true;
    v.run_blob(blob, false);  // never from a range job
    v.w->in_range = false;
    CHECK(calls == 1);
}

}  // namespace

int main()
{
    test::section("calc: inputs", inputs);
    test::section("calc: operators", operators);
    test::section("calc: modifier output and random draws", out_mods_and_random);
    test::section("ABL-A-5 calc verifier cases", verifier_cases);
    test::section("ABL-A-5 calc verifier matches an exhaustive walk of 40000 random programs", verifier_random);
    test::section("calc: native binding", native);
    test::section("calc: no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
