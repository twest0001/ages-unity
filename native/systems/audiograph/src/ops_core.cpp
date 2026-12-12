// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The core op table: the variable ops (DESIGN section 2.4), ported in epic/graph.
#include "epic/graph/variable_ops.hpp"

namespace ages {
namespace ag {

// g_variable_op_count is not a constant expression, so the count is repeated here:
// 10 variable types times (set, get, get_delayed). test_blob checks it.
constexpr uint32_t kVariableOps = 30;

const OpTable g_ops_core = {g_variable_ops, kVariableOps, 0, nullptr, 0, 0};

} // namespace ag
} // namespace ages
