// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Count expressions: precedence, functions, errors, allocation failure.
#include <string.h>

#include "ages/epic/ages_deform_epic.h"
#include "tests/test_support.hpp"

using ages::Array;
using ages::Host;
using ages::deform::ExprOp;
namespace epic = ages::deform::epic;

namespace {

const char* const kNames[] = {"Vertex", "Triangle"};
const float kValues[] = {10.0f, 4.0f};

float eval(const Host& host, const char* text)
{
    Array<ExprOp> ops(host);
    CHECK(epic::expr_parse(text, static_cast<uint32_t>(strlen(text)), kNames, 2, ops, nullptr) == AGES_OK);
    return epic::expr_eval(ops.data(), ops.size(), kValues, 2);
}

void rejects(const Host& host, const char* text)
{
    Array<ExprOp> ops(host);
    CHECK(ops.push(ExprOp{0, 1.0f}));
    epic::ExprError error = {};
    CHECK(epic::expr_parse(text, static_cast<uint32_t>(strlen(text)), kNames, 2, ops, &error) == AGES_ERR_INVALID_ARG);
    CHECK(ops.size() == 1);  // left as it was
    CHECK(error.message[0] != '\0');
    CHECK(error.begin <= error.end);
}

}  // namespace

int main()
{
    TestHost test_host;
    const Host host(&test_host.api);

    CHECK(eval(host, "Vertex") == 10.0f);
    CHECK(eval(host, " Vertex * 3 + Triangle ") == 34.0f);
    CHECK(eval(host, "2 + 3 * 4") == 14.0f);
    CHECK(eval(host, "(2 + 3) * 4") == 20.0f);
    CHECK(eval(host, "2 ** 3 ** 2") == 512.0f);  // right associative
    CHECK(eval(host, "-2 ** 2") == 4.0f);        // negate binds tightest
    CHECK(eval(host, "2 * -3") == -6.0f);
    CHECK(eval(host, "7 // 2") == 3.0f);
    CHECK(eval(host, "7 % 4") == 3.0f);
    CHECK(eval(host, "1 / 0") == 0.0f);
    CHECK(eval(host, "1 // 0") == 0.0f);
    CHECK(eval(host, "1 % 0") == 0.0f);
    CHECK(eval(host, "max(Vertex, Triangle)") == 10.0f);
    CHECK(eval(host, "min(Vertex, max(1, 2))") == 2.0f);
    CHECK(eval(host, "clamp(Vertex, 0, 8)") == 8.0f);
    CHECK(eval(host, "ceil(Vertex / 4)") == 3.0f);
    CHECK(eval(host, "round(2.5)") == 3.0f);
    CHECK(eval(host, "1.5e2") == 150.0f);
    CHECK(eval(host, "floor(pi())") == 3.0f);

    const char* const bad[] = {"1 +", "(1", "1)", "()", "1 2", "Bone", "foo(1)", "max(1)", "max(1,)",
                               "max(,1)", "1,2", "2x", "$", ".", "sin()", "Vertex (1)"};
    for (const char* text : bad) rejects(host, text);

    {  // every allocation may fail
        for (long n = 0; n < 4; ++n) {
            Array<ExprOp> ops(host);
            test_host.fail_after = n;
            const ages_result r = epic::expr_parse("1+2+3+4+5+6+7+8+9+10", 20, kNames, 2, ops, nullptr);
            test_host.fail_after = -1;
            CHECK(r == AGES_OK || ops.size() == 0);
        }
    }

    CHECK(test_host.live == 0);
    return 0;
}
