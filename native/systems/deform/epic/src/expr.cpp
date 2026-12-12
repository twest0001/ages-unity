// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusExpressionEvaluator.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: flat bytecode and fixed stacks instead of UE containers; no quoted
// identifiers; a function name must be directly followed by "("; unary minus is
// also accepted after a binary operator; unbalanced expressions are rejected at
// parse time.

#include "ages/epic/ages_deform_epic.h"

#include <math.h>
#include <string.h>

#include "ages/core/dmath.hpp"

namespace ages {
namespace deform {
namespace epic {
namespace {

constexpr uint32_t kMaxLength = 256;  // bytes of expression text; bounds every stack
constexpr float kEulersNumber = 2.71828182845904523536f;

// Operator tokens. The first eight are also the bytecode operators.
enum Token : int32_t {
    TOK_NEGATE = 0,
    TOK_ADD,
    TOK_SUB,
    TOK_MUL,
    TOK_DIV,
    TOK_MOD,
    TOK_POW,
    TOK_FLOORDIV,
    TOK_OPEN,
    TOK_CLOSE,
    TOK_COMMA,
    TOK_IDENT,
    TOK_NUMBER,
    TOK_NONE
};
constexpr int32_t OP_CONST = 32;
constexpr int32_t OP_VAR = 33;
constexpr int32_t OP_FUNC = 64;  // + index into kFunctions

const int32_t kPrecedence[] = {5, 1, 1, 2, 2, 3, 4, 3, 0, 0, 0};

struct Function {
    const char* name;
    uint32_t args;
};
const Function kFunctions[] = {
    {"clamp", 3}, {"min", 2},  {"max", 2},  {"abs", 1},   {"round", 1}, {"ceil", 1}, {"floor", 1},
    {"sin", 1},   {"cos", 1},  {"tan", 1},  {"asin", 1},  {"acos", 1},  {"atan", 1}, {"sqrt", 1},
    {"isqrt", 1}, {"log", 1},  {"exp", 1},  {"pi", 0},    {"e", 0},
};
constexpr uint32_t kFunctionCount = sizeof(kFunctions) / sizeof(kFunctions[0]);

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool is_operator(int32_t token) { return token >= TOK_NEGATE && token <= TOK_FLOORDIV; }

bool name_equals(const char* name, const char* text, uint32_t length)
{
    return strlen(name) == length && memcmp(name, text, length) == 0;
}

// Digits, an optional fraction and an optional exponent. Locale independent.
bool parse_number(const char* text, uint32_t length, uint32_t& at, float* out)
{
    uint32_t i = at;
    double value = 0.0;
    int32_t scale = 0;
    uint32_t digits = 0;
    for (; i < length && is_digit(text[i]); ++i, ++digits) value = value * 10.0 + (text[i] - '0');
    if (i < length && text[i] == '.') {
        for (++i; i < length && is_digit(text[i]); ++i, ++digits, --scale) value = value * 10.0 + (text[i] - '0');
    }
    if (digits == 0) return false;
    if (i + 1 < length && (text[i] == 'e' || text[i] == 'E')) {
        uint32_t j = i + 1;
        const bool negative = text[j] == '-';
        if (text[j] == '-' || text[j] == '+') ++j;
        int32_t exponent = 0;
        uint32_t exponent_digits = 0;
        for (; j < length && is_digit(text[j]); ++j, ++exponent_digits) {
            if (exponent < 100) exponent = exponent * 10 + (text[j] - '0');
        }
        if (exponent_digits) {
            scale += negative ? -exponent : exponent;
            i = j;
        }
    }
    for (; scale > 0; --scale) value *= 10.0;
    for (; scale < 0; ++scale) value /= 10.0;
    *out = static_cast<float>(value);
    at = i;
    return true;
}

struct Pending {
    int32_t token;
    uint32_t begin;
};
struct Call {
    uint32_t function;
    uint32_t commas;
    uint32_t operator_depth;
    uint32_t op_count;
    uint32_t begin;
};

ages_result fail(Array<ExprOp>& ops, uint32_t keep, ExprError* out, const char* message, uint32_t begin, uint32_t end)
{
    ops.resize(keep);  // shrinking never allocates
    if (out) {
        out->begin = begin;
        out->end = end;
        uint32_t i = 0;
        for (; message[i] && i + 1 < sizeof(out->message); ++i) out->message[i] = message[i];
        out->message[i] = '\0';
    }
    return AGES_ERR_INVALID_ARG;
}

}  // namespace

ages_result expr_parse(const char* text, uint32_t length, const char* const* names, uint32_t name_count,
                       Array<ExprOp>& ops, ExprError* out_error)
{
    const uint32_t keep = ops.size();
    if (length > kMaxLength) return fail(ops, keep, out_error, "Expression is too long", 0, length);

    Pending stack[kMaxLength] = {};
    Call calls[32] = {};
    uint32_t depth = 0;
    uint32_t call_depth = 0;
    int32_t last = TOK_NONE;
    uint32_t last_ident_begin = 0;
    uint32_t last_ident_end = 0;
    uint32_t at = 0;

    auto emit = [&](int32_t op, float value) { return ops.push(ExprOp{op, value}); };

    for (;;) {
        while (at < length && is_space(text[at])) ++at;
        if (at >= length) break;
        const uint32_t begin = at;
        const char c = text[at];
        int32_t token = TOK_NONE;
        float number = 0.0f;
        switch (c) {
            case '+': token = TOK_ADD; ++at; break;
            case '-': token = TOK_SUB; ++at; break;
            case '%': token = TOK_MOD; ++at; break;
            case '(': token = TOK_OPEN; ++at; break;
            case ')': token = TOK_CLOSE; ++at; break;
            case ',': token = TOK_COMMA; ++at; break;
            case '*':
                token = TOK_MUL;
                ++at;
                if (at < length && text[at] == '*') { token = TOK_POW; ++at; }
                break;
            case '/':
                token = TOK_DIV;
                ++at;
                if (at < length && text[at] == '/') { token = TOK_FLOORDIV; ++at; }
                break;
            default:
                if (is_digit(c) || c == '.') {
                    if (!parse_number(text, length, at, &number))
                        return fail(ops, keep, out_error, "Invalid number", begin, begin + 1);
                    token = TOK_NUMBER;
                } else if (is_alpha(c)) {
                    while (at < length && (is_alpha(text[at]) || is_digit(text[at]))) ++at;
                    token = TOK_IDENT;
                } else {
                    return fail(ops, keep, out_error, "Unexpected character", begin, begin + 1);
                }
        }

        const bool value_before = last == TOK_IDENT || last == TOK_NUMBER || last == TOK_CLOSE;
        if (token == TOK_IDENT || token == TOK_NUMBER) {
            if (value_before) return fail(ops, keep, out_error, "Expected an operator", begin, at);
            if (token == TOK_NUMBER) {
                if (!emit(OP_CONST, number)) return fail(ops, keep, out_error, "Out of memory", begin, at);
            } else {
                last_ident_begin = begin;
                last_ident_end = at;
                uint32_t peek = at;
                while (peek < length && is_space(text[peek])) ++peek;
                if (peek >= length || text[peek] != '(') {
                    uint32_t index = 0;
                    while (index < name_count && !name_equals(names[index], text + begin, at - begin)) ++index;
                    if (index == name_count) return fail(ops, keep, out_error, "Unknown identifier", begin, at);
                    if (!emit(OP_VAR, static_cast<float>(index)))
                        return fail(ops, keep, out_error, "Out of memory", begin, at);
                }
            }
        } else if (token == TOK_SUB && !value_before) {
            stack[depth++] = Pending{TOK_NEGATE, begin};
            token = TOK_NEGATE;
        } else if (token == TOK_OPEN) {
            if (last == TOK_CLOSE || last == TOK_NUMBER)
                return fail(ops, keep, out_error, "Expected an operator", begin, at);
            stack[depth++] = Pending{TOK_OPEN, begin};
            if (last == TOK_IDENT) {
                uint32_t f = 0;
                const uint32_t n = last_ident_end - last_ident_begin;
                while (f < kFunctionCount && !name_equals(kFunctions[f].name, text + last_ident_begin, n)) ++f;
                if (f == kFunctionCount)
                    return fail(ops, keep, out_error, "Unknown function", last_ident_begin, last_ident_end);
                if (call_depth == 32) return fail(ops, keep, out_error, "Nested too deeply", begin, at);
                calls[call_depth++] = Call{f, 0, depth, ops.size(), last_ident_begin};
            }
        } else if (token == TOK_CLOSE) {
            const bool empty_call = last == TOK_OPEN && call_depth && calls[call_depth - 1].operator_depth == depth;
            if (is_operator(last) || last == TOK_COMMA)
                return fail(ops, keep, out_error, "Expected an expression", begin, at);
            if (last == TOK_OPEN && !empty_call) return fail(ops, keep, out_error, "Empty parentheses", begin, at);
            while (depth && stack[depth - 1].token != TOK_OPEN) {
                if (!emit(stack[--depth].token, 0.0f)) return fail(ops, keep, out_error, "Out of memory", begin, at);
            }
            if (!depth) return fail(ops, keep, out_error, "Mismatched parentheses", begin, at);
            if (call_depth && calls[call_depth - 1].operator_depth == depth) {
                const Call call = calls[--call_depth];
                const uint32_t args = call.commas + (call.op_count != ops.size() ? 1u : 0u);
                if (args != kFunctions[call.function].args)
                    return fail(ops, keep, out_error, "Wrong argument count", call.begin, at);
                if (!emit(OP_FUNC + static_cast<int32_t>(call.function), 0.0f))
                    return fail(ops, keep, out_error, "Out of memory", begin, at);
            }
            --depth;
        } else if (token == TOK_COMMA) {
            if (!value_before) return fail(ops, keep, out_error, "Expected an expression", begin, at);
            while (depth && stack[depth - 1].token != TOK_OPEN) {
                if (!emit(stack[--depth].token, 0.0f)) return fail(ops, keep, out_error, "Out of memory", begin, at);
            }
            if (!call_depth || calls[call_depth - 1].operator_depth != depth)
                return fail(ops, keep, out_error, "Unexpected comma", begin, at);
            ++calls[call_depth - 1].commas;
        } else {  // binary operator
            if (!value_before) return fail(ops, keep, out_error, "Expected an expression", begin, at);
            const bool right = token == TOK_POW;
            while (depth) {
                const int32_t top = kPrecedence[stack[depth - 1].token];
                if (right ? top <= kPrecedence[token] : top < kPrecedence[token]) break;
                if (!emit(stack[--depth].token, 0.0f)) return fail(ops, keep, out_error, "Out of memory", begin, at);
            }
            stack[depth++] = Pending{token, begin};
        }
        last = token;
    }

    if (is_operator(last)) return fail(ops, keep, out_error, "Expected an expression", length, length);
    while (depth) {
        const Pending p = stack[--depth];
        if (p.token == TOK_OPEN) return fail(ops, keep, out_error, "Mismatched parentheses", p.begin, p.begin + 1);
        if (!emit(p.token, 0.0f)) return fail(ops, keep, out_error, "Out of memory", 0, length);
    }
    return AGES_OK;
}

float expr_eval(const ExprOp* ops, uint32_t count, const float* values, uint32_t value_count)
{
    if (!count) return 0.0f;
    float stack[kMaxLength] = {};
    uint32_t top = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t op = ops[i].op;
        if (op == OP_CONST || op == OP_VAR) {
            if (top == kMaxLength) return 0.0f;
            float v = ops[i].value;
            if (op == OP_VAR) {
                const uint32_t index = v >= 0.0f && v < static_cast<float>(value_count) ? static_cast<uint32_t>(v) : value_count;
                v = index < value_count ? values[index] : 0.0f;
            }
            stack[top++] = v;
        } else if (op == TOK_NEGATE) {
            if (!top) return 0.0f;
            stack[top - 1] = -stack[top - 1];
        } else if (op > TOK_NEGATE && op <= TOK_FLOORDIV) {
            if (top < 2) return 0.0f;
            const float b = stack[--top];
            const float a = stack[top - 1];
            float r = 0.0f;
            switch (op) {
                case TOK_ADD: r = a + b; break;
                case TOK_SUB: r = a - b; break;
                case TOK_MUL: r = a * b; break;
                case TOK_DIV: r = b != 0.0f ? a / b : 0.0f; break;
                case TOK_MOD: r = b != 0.0f ? fmodf(a, b) : 0.0f; break;
                case TOK_POW: r = powf(a, b); break;
                default: r = b != 0.0f ? floorf(a / b) : 0.0f; break;
            }
            stack[top - 1] = r;
        } else {
            const uint32_t f = static_cast<uint32_t>(op - OP_FUNC);
            if (op < OP_FUNC || f >= kFunctionCount || top < kFunctions[f].args) return 0.0f;
            const uint32_t args = kFunctions[f].args;
            if (!args && top == kMaxLength) return 0.0f;
            top -= args;
            const float* a = stack + top;
            float r = 0.0f;
            switch (f) {
                case 0: r = a[0] < a[1] ? a[1] : (a[0] < a[2] ? a[0] : a[2]); break;
                case 1: r = a[0] < a[1] ? a[0] : a[1]; break;
                case 2: r = a[0] > a[1] ? a[0] : a[1]; break;
                case 3: r = fabsf(a[0]); break;
                case 4: r = floorf(a[0] + 0.5f); break;
                case 5: r = ceilf(a[0]); break;
                case 6: r = floorf(a[0]); break;
                case 7: r = dmath::sin(a[0]); break;
                case 8: r = dmath::cos(a[0]); break;
                case 9: r = dmath::sin(a[0]) / dmath::cos(a[0]); break;
                case 10: r = dmath::atan2(a[0], dmath::sqrt(fmaxf(0.0f, 1.0f - a[0] * a[0]))); break;
                case 11: r = dmath::atan2(dmath::sqrt(fmaxf(0.0f, 1.0f - a[0] * a[0])), a[0]); break;
                case 12: r = dmath::atan2(a[0], 1.0f); break;
                case 13: r = dmath::sqrt(a[0]); break;
                case 14: r = 1.0f / dmath::sqrt(a[0]); break;
                case 15: r = logf(a[0]); break;
                case 16: r = expf(a[0]); break;
                case 17: r = dmath::kPi; break;
                default: r = kEulersNumber; break;
            }
            stack[top++] = r;
        }
    }
    return top == 1 ? stack[0] : 0.0f;
}

}  // namespace epic
}  // namespace deform
}  // namespace ages
