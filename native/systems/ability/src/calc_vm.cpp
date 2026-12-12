// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Calc programs (ages_ability_calc.h): verifier and interpreter. Forward jumps
// only, stack depth proven before a program is accepted, every operation total.
#include <string.h>

#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

bool span_ok(const ages_ab_span& s, uint64_t elem, uint64_t size, uint32_t align)
{
    return s.offset % align == 0 && s.offset <= size && s.count <= (size - s.offset) / elem;
}

// pops and pushes of an opcode; false if unknown.
bool stack_effect(uint8_t op, uint32_t* pops, uint32_t* pushes)
{
    uint32_t in = 0, out = 0;
    if (op == AGES_AB_OP_NOP || op == AGES_AB_OP_JMP) {
    } else if (op == AGES_AB_OP_PUSH || op == AGES_AB_OP_CAPTURE || op == AGES_AB_OP_SBC || op == AGES_AB_OP_INPUT
               || op == AGES_AB_OP_HAS_TAG) {
        out = 1;
    } else if (op == AGES_AB_OP_CURVE || op == AGES_AB_OP_NEG || op == AGES_AB_OP_ABS || op == AGES_AB_OP_FLOOR
               || op == AGES_AB_OP_CEIL || op == AGES_AB_OP_ROUND || op == AGES_AB_OP_SQRT || op == AGES_AB_OP_POWI
               || op == AGES_AB_OP_NOT) {
        in = out = 1;
    } else if ((op >= AGES_AB_OP_ADD && op <= AGES_AB_OP_MAX) || (op >= AGES_AB_OP_LT && op <= AGES_AB_OP_OR)) {
        in = 2;
        out = 1;
    } else if (op == AGES_AB_OP_CLAMP || op == AGES_AB_OP_LERP || op == AGES_AB_OP_SELECT) {
        in = 3;
        out = 1;
    } else if (op == AGES_AB_OP_DUP) {
        in = 1;
        out = 2;
    } else if (op == AGES_AB_OP_SWAP) {
        in = out = 2;
    } else if (op == AGES_AB_OP_POP || op == AGES_AB_OP_JZ || op == AGES_AB_OP_OUT_MOD || op == AGES_AB_OP_RETURN) {
        in = 1;
    } else {
        return false;
    }
    *pops = in;
    *pushes = out;
    return true;
}

float finite_or_zero(float v) { return v - v == 0.0f ? v : 0.0f; }

float round_away(float v)  // half away from zero, without a libm call
{
    const float a = __builtin_fabsf(v);
    float r = __builtin_floorf(a);
    if (a - r >= 0.5f) r += 1.0f;
    return __builtin_copysignf(r, v);
}

}  // namespace

ages_result calc_validate(Host host, const void* blob, uint64_t size)
{
    if (size < sizeof(ages_ab_calc_program)) return AGES_ERR_CORRUPT_DATA;
    const ages_ab_calc_program& p = *static_cast<const ages_ab_calc_program*>(blob);
    if (p.purpose < AGES_AB_CALC_MAGNITUDE || p.purpose > AGES_AB_CALC_META_RULE || (p.flags & ~AGES_AB_CALC_NATIVE)
        || !span_ok(p.captures, sizeof(ages_ab_calc_capture), size, 4) || p.captures.count > AGES_AB_CALC_MAX_CAPTURES
        || !span_ok(p.code, sizeof(ages_ab_calc_instr), size, 4) || p.code.count > AGES_AB_CALC_MAX_CODE)
        return AGES_ERR_CORRUPT_DATA;
    const uint8_t* base = static_cast<const uint8_t*>(blob);
    const ages_ab_calc_capture* caps = reinterpret_cast<const ages_ab_calc_capture*>(base + p.captures.offset);
    for (uint32_t i = 0; i < p.captures.count; ++i)
        if (!caps[i].attribute || caps[i].source < 0 || caps[i].source > 1 || caps[i].attr_calc < 0 || caps[i].attr_calc > 2)
            return AGES_ERR_CORRUPT_DATA;
    if (p.flags & AGES_AB_CALC_NATIVE) return p.code.count ? AGES_ERR_CORRUPT_DATA : AGES_OK;

    // Jumps go forward only, so one pass in order sees every predecessor of an
    // instruction before it. Track the range of stack depths on arrival.
    const ages_ab_calc_instr* code = reinterpret_cast<const ages_ab_calc_instr*>(base + p.code.offset);
    const uint32_t n = p.code.count;
    struct Depth {
        uint8_t lo, hi;
    };
    Array<Depth> depth(host, AGES_MEM_TEMP);
    if (!depth.resize(n + 1)) return AGES_ERR_OUT_OF_MEMORY;
    for (Depth& d : depth) d = Depth{0xFF, 0};
    depth[0] = Depth{0, 0};
    const auto flow = [&](uint32_t to, uint32_t lo, uint32_t hi) {
        Depth& d = depth[to];
        if (lo < d.lo) d.lo = uint8_t(lo);
        if (hi > d.hi) d.hi = uint8_t(hi);
    };
    for (uint32_t pc = 0; pc < n; ++pc) {
        const ages_ab_calc_instr& in = code[pc];
        uint32_t pops = 0, pushes = 0;
        if (!stack_effect(in.op, &pops, &pushes)) return AGES_ERR_CORRUPT_DATA;
        if ((in.op == AGES_AB_OP_CAPTURE && in.a >= p.captures.count)
            || (in.op == AGES_AB_OP_INPUT && in.a > AGES_AB_IN_RANDOM)
            || (in.op == AGES_AB_OP_HAS_TAG && in.a > AGES_AB_TAGS_OF_SPEC)
            || (in.op == AGES_AB_OP_OUT_MOD && (in.a > 5 || !in.imm)))
            return AGES_ERR_CORRUPT_DATA;
        if ((in.op == AGES_AB_OP_JZ || in.op == AGES_AB_OP_JMP) && uint64_t(pc) + 1 + in.b > n) return AGES_ERR_CORRUPT_DATA;
        const Depth d = depth[pc];
        if (d.lo == 0xFF) continue;  // unreachable
        if (d.lo < pops || d.hi - pops + pushes > AGES_AB_CALC_MAX_STACK) return AGES_ERR_CORRUPT_DATA;
        const uint32_t lo = d.lo - pops + pushes, hi = d.hi - pops + pushes;
        if (in.op == AGES_AB_OP_JMP) {
            flow(pc + 1 + in.b, lo, hi);
            continue;
        }
        if (in.op == AGES_AB_OP_RETURN) continue;
        if (in.op == AGES_AB_OP_JZ) flow(pc + 1 + in.b, lo, hi);
        flow(pc + 1, lo, hi);
    }
    return AGES_OK;
}

bool calc_needs_main(const void* blob)
{
    const ages_ab_calc_program& p = *static_cast<const ages_ab_calc_program*>(blob);
    if (p.flags & AGES_AB_CALC_NATIVE) return true;
    const ages_ab_calc_instr* code =
        reinterpret_cast<const ages_ab_calc_instr*>(static_cast<const uint8_t*>(blob) + p.code.offset);
    for (uint32_t i = 0; i < p.code.count; ++i)
        if (code[i].op == AGES_AB_OP_INPUT && code[i].a == AGES_AB_IN_RANDOM) return true;
    return false;
}

bool calc_run(const Asset& asset, const CalcInput& in, ages_ab_calc_result* out)
{
    memset(out, 0, sizeof *out);
    World& w = *in.world;
    const Context& ctx = *w.ctx;
    const ages_ab_calc_program& p = calc_program(asset);

    if (p.flags & AGES_AB_CALC_NATIVE) {
        if (w.in_range) return false;
        const NativeCalc* native = nullptr;
        for (const NativeCalc& c : ctx.natives)
            if (c.id == asset.id) native = &c;
        if (!native) return false;
        ages_ab_calc_args args = {};
        args.size = sizeof args;
        args.version = AGES_AB_CALC_ARGS_VERSION;
        args.purpose = p.purpose;
        args.world = ages_ab_world{w.handle};
        args.source = in.source;
        args.target = in.target;
        args.effect_def = in.spec ? in.spec->def : 0;
        args.effect = in.effect;
        args.level = in.level;
        args.stack_count = in.stacks;
        args.ability_level = in.ability_level;
        args.meta_value = in.meta;
        args.captures = in.captures;
        args.capture_count = in.capture_count;
        if (in.spec) {
            args.sbc_tags = in.spec->sbc_tags;
            args.sbc_values = in.spec->sbc_values;
            args.sbc_count = in.spec->sbc_count < 4 ? in.spec->sbc_count : 4;
        }
        args.source_tags = in.source_tags.ids;
        args.source_tag_count = in.source_tags.count;
        args.target_tags = in.target_tags.ids;
        args.target_tag_count = in.target_tags.count;
        ages_ab_calc_result r = {};
        if (native->fn(native->user, &args, &r) != AGES_OK || r.mod_count > AGES_AB_CALC_MAX_OUT_MODS) {
            logf(ctx, AGES_LOG_WARN, "native calc %llu failed", static_cast<unsigned long long>(asset.id));
            return false;
        }
        r.value = finite_or_zero(r.value);
        for (uint32_t i = 0; i < r.mod_count; ++i) r.mods[i].magnitude = finite_or_zero(r.mods[i].magnitude);
        *out = r;
        return true;
    }

    const ages_ab_calc_instr* code = reinterpret_cast<const ages_ab_calc_instr*>(asset.blob + p.code.offset);
    const uint32_t n = p.code.count;
    float s[AGES_AB_CALC_MAX_STACK];
    uint32_t sp = 0;
    for (uint32_t pc = 0; pc < n; ++pc) {
        const ages_ab_calc_instr& i = code[pc];
        float a, b, c;
        switch (i.op) {
        case AGES_AB_OP_NOP: break;
        case AGES_AB_OP_PUSH:
            memcpy(&a, &i.imm, 4);
            s[sp++] = finite_or_zero(a);
            break;
        case AGES_AB_OP_CAPTURE: s[sp++] = i.a < in.capture_count ? finite_or_zero(in.captures[i.a]) : 0.0f; break;
        case AGES_AB_OP_SBC:
            a = 0.0f;
            if (in.spec)
                for (uint32_t k = 0; k < in.spec->sbc_count && k < 4; ++k)
                    if (in.spec->sbc_tags[k] == i.imm) a = in.spec->sbc_values[k];
            s[sp++] = finite_or_zero(a);
            break;
        case AGES_AB_OP_INPUT:
            switch (i.a) {
            case AGES_AB_IN_LEVEL: a = in.level; break;
            case AGES_AB_IN_STACKS: a = in.stacks; break;
            case AGES_AB_IN_ABILITY_LEVEL: a = in.ability_level; break;
            case AGES_AB_IN_META: a = in.meta; break;
            case AGES_AB_IN_DURATION: a = in.duration; break;
            case AGES_AB_IN_PERIOD: a = in.period; break;
            default: a = w.in_range ? 0.0f : w.rng.next_float(); break;  // RANGE draws would race
            }
            s[sp++] = finite_or_zero(a);
            break;
        case AGES_AB_OP_CURVE: s[sp - 1] = finite_or_zero(curve_eval(ctx, i.imm, s[sp - 1])); break;
        case AGES_AB_OP_HAS_TAG: {
            const tags::Span set = i.a == AGES_AB_TAGS_OF_SOURCE ? in.source_tags
                : i.a == AGES_AB_TAGS_OF_TARGET                  ? in.target_tags
                                                                 : in.spec_tags;
            s[sp++] = tags::contains(set, i.imm) ? 1.0f : 0.0f;
            break;
        }
        case AGES_AB_OP_NEG: s[sp - 1] = -s[sp - 1]; break;
        case AGES_AB_OP_ABS: s[sp - 1] = __builtin_fabsf(s[sp - 1]); break;
        case AGES_AB_OP_FLOOR: s[sp - 1] = __builtin_floorf(s[sp - 1]); break;
        case AGES_AB_OP_CEIL: s[sp - 1] = __builtin_ceilf(s[sp - 1]); break;
        case AGES_AB_OP_ROUND: s[sp - 1] = round_away(s[sp - 1]); break;
        case AGES_AB_OP_SQRT: s[sp - 1] = s[sp - 1] > 0.0f ? __builtin_sqrtf(s[sp - 1]) : 0.0f; break;
        case AGES_AB_OP_NOT: s[sp - 1] = s[sp - 1] == 0.0f ? 1.0f : 0.0f; break;
        case AGES_AB_OP_POWI: {
            const int32_t e = int16_t(i.b);
            uint32_t k = uint32_t(e < 0 ? -e : e);
            float base = s[sp - 1], r = 1.0f;
            while (k) {
                if (k & 1u) r *= base;
                base *= base;
                k >>= 1;
            }
            if (e < 0) r = r != 0.0f ? 1.0f / r : 0.0f;
            s[sp - 1] = finite_or_zero(r);
            break;
        }
        case AGES_AB_OP_DUP:
            s[sp] = s[sp - 1];
            ++sp;
            break;
        case AGES_AB_OP_SWAP:
            a = s[sp - 1];
            s[sp - 1] = s[sp - 2];
            s[sp - 2] = a;
            break;
        case AGES_AB_OP_POP: --sp; break;
        case AGES_AB_OP_CLAMP:
            c = s[--sp];
            b = s[--sp];
            a = s[sp - 1];
            if (a < b) a = b;
            if (a > c) a = c;
            s[sp - 1] = a;
            break;
        case AGES_AB_OP_LERP:
            c = s[--sp];
            b = s[--sp];
            a = s[sp - 1];
            s[sp - 1] = finite_or_zero(a + (b - a) * c);
            break;
        case AGES_AB_OP_SELECT:
            c = s[--sp];
            b = s[--sp];
            a = s[sp - 1];
            s[sp - 1] = a != 0.0f ? b : c;
            break;
        case AGES_AB_OP_JZ:
            if (s[--sp] == 0.0f) pc += i.b;
            break;
        case AGES_AB_OP_JMP: pc += i.b; break;
        case AGES_AB_OP_OUT_MOD:
            a = s[--sp];
            if (out->mod_count < AGES_AB_CALC_MAX_OUT_MODS)
                out->mods[out->mod_count++] = ages_ab_calc_mod{i.imm, int32_t(i.a), a, 0};
            break;
        case AGES_AB_OP_RETURN:
            out->value = s[--sp];
            return true;
        default: {  // binary operators
            b = s[--sp];
            a = s[sp - 1];
            float r = 0.0f;
            switch (i.op) {
            case AGES_AB_OP_ADD: r = a + b; break;
            case AGES_AB_OP_SUB: r = a - b; break;
            case AGES_AB_OP_MUL: r = a * b; break;
            case AGES_AB_OP_DIV: r = __builtin_fabsf(b) < 1e-8f ? 0.0f : a / b; break;
            case AGES_AB_OP_MIN: r = a < b ? a : b; break;
            case AGES_AB_OP_MAX: r = a > b ? a : b; break;
            case AGES_AB_OP_LT: r = a < b; break;
            case AGES_AB_OP_LE: r = a <= b; break;
            case AGES_AB_OP_GT: r = a > b; break;
            case AGES_AB_OP_GE: r = a >= b; break;
            case AGES_AB_OP_EQ: r = a == b; break;
            case AGES_AB_OP_NE: r = a != b; break;
            case AGES_AB_OP_AND: r = a != 0.0f && b != 0.0f; break;
            case AGES_AB_OP_OR: r = a != 0.0f || b != 0.0f; break;
            default: break;
            }
            s[sp - 1] = finite_or_zero(r);
            break;
        }
        }
    }
    return true;
}

}  // namespace ab
}  // namespace ages
