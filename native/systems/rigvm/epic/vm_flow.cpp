// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/RigVM/Source/RigVM/Private/RigVMFunctions/RigVMFunction_ControlFlow.cpp,
//           Private/RigVMFunctions/Execution/RigVMFunction_ForLoop.cpp,
//           Private/RigVMCore/RigVMStruct.cpp (GetRatioFromIndex), RigVMDispatch_Switch.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Control-flow nodes. A node with exec blocks is called repeatedly: each call
// names the block to run next in its hidden output (0 on the first call, because
// the program zeroes it), and the program jumps back after the block.

#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

uint32_t block_of(const Node& n) { return n.get<uint32_t>(n.operand_count - 1); }
uint32_t completed() { return ages_name_id(AGES_RIGVM_BRANCH_COMPLETED); }

void sequence(const Node& n)
{
    const uint32_t block = block_of(n);
    if (block == 0) n.set_block(ages_name_id("a"));
    else if (block == ages_name_id("a")) n.set_block(ages_name_id("b"));
    else n.set_block(completed());
}

// operands: condition
void branch(const Node& n)
{
    if (block_of(n) == 0) n.set_block(ages_name_id(n.get<uint32_t>(0) ? "true" : "false"));
    else n.set_block(completed());
}

// operands: index. An index with no case runs "completed" only.
void switch_int(const Node& n)
{
    if (block_of(n) != 0) {
        n.set_block(completed());
        return;
    }
    static const char* const kCases[] = {"case0", "case1", "case2", "case3"};
    const int32_t index = n.get<int32_t>(0);
    n.set_block(index >= 0 && index < 4 ? ages_name_id(kCases[index]) : completed());
}

// operands: count, index, ratio
void for_loop(const Node& n)
{
    const int32_t count = n.get<int32_t>(0);
    int32_t index = n.get<int32_t>(1);
    const uint32_t block = block_of(n);
    uint32_t next = block;
    if (block == 0) {
        index = 0;
        next = ages_name_id("execute");
    } else if (block == ages_name_id("execute")) {
        index++;
    }
    if (index >= count) next = completed();  // >= also ends a negative count
    n.set<int32_t>(1, index);
    // FRigVMStruct::GetRatioFromIndex: the clamped index over count - 1.
    float ratio = 0.0f;
    if (count > 1) {
        const int32_t i = index < 0 ? 0 : index > count - 1 ? count - 1 : index;
        ratio = static_cast<float>(i) / static_cast<float>(count - 1);
    }
    n.set<float>(2, ratio);
    n.set_block(next);
}

struct RunOnceState {
    uint32_t has_run;
    uint32_t pad;
};

void run_once(const Node& n)
{
    if (block_of(n) == 0) {
        RunOnceState* s = reinterpret_cast<RunOnceState*>(n.state());
        if (!s->has_run) {
            s->has_run = 1;
            n.set_block(ages_name_id("once"));
            return;
        }
    }
    n.set_block(completed());
}

uint32_t value_bytes(int32_t type)
{
    switch (type) {
    case AGES_RIGVM_TYPE_VEC2: return 8;
    case AGES_RIGVM_TYPE_VEC3: return 12;
    case AGES_RIGVM_TYPE_QUAT: return 16;
    case AGES_RIGVM_TYPE_TRANSFORM: return 48;
    case AGES_RIGVM_TYPE_ITEM: return 8;
    default: return 4;
    }
}

// operands: condition, if_true, if_false, result
void if_value(const Node& n)
{
    memmove(n.ptr(3), n.ptr(n.get<uint32_t>(0) ? 1 : 2), value_bytes(n.record->value_type));
}

// operands: index, v0, v1, v2, v3, result. The index is clamped.
void select_value(const Node& n)
{
    int32_t index = n.get<int32_t>(0);
    index = index < 0 ? 0 : (index > 3 ? 3 : index);
    memmove(n.ptr(5), n.ptr(1 + static_cast<uint32_t>(index)), value_bytes(n.record->value_type));
}

const uint32_t kBlock = AGES_RIGVM_PIN_EXEC_BLOCK;
constexpr int32_t kIn = AGES_RIGVM_PIN_INPUT;
constexpr int32_t kOut = AGES_RIGVM_PIN_OUTPUT;
constexpr int32_t kExec = AGES_RIGVM_TYPE_EXEC;
constexpr int32_t kAny = AGES_RIGVM_TYPE_GENERIC;

const PinDef kEventPins[] = {{"then", kExec, kOut, 0, {}}};
const PinDef kSequencePins[] = {{"exec", kExec, kIn, 0, {}},
                                {"a", kExec, kOut, kBlock, {}},
                                {"b", kExec, kOut, kBlock, {}},
                                {"completed", kExec, kOut, kBlock, {}}};
const PinDef kBranchPins[] = {{"exec", kExec, kIn, 0, {}},
                              {"condition", AGES_RIGVM_TYPE_BOOL, kIn, 0, {}},
                              {"true", kExec, kOut, kBlock, {}},
                              {"false", kExec, kOut, kBlock, {}},
                              {"completed", kExec, kOut, kBlock, {}}};
const PinDef kSwitchPins[] = {{"exec", kExec, kIn, 0, {}},
                              {"index", AGES_RIGVM_TYPE_INT, kIn, 0, {}},
                              {"case0", kExec, kOut, kBlock, {}},
                              {"case1", kExec, kOut, kBlock, {}},
                              {"case2", kExec, kOut, kBlock, {}},
                              {"case3", kExec, kOut, kBlock, {}},
                              {"completed", kExec, kOut, kBlock, {}}};
const PinDef kForPins[] = {{"exec", kExec, kIn, 0, {}},
                           {"count", AGES_RIGVM_TYPE_INT, kIn, 0, {1}},
                           {"index", AGES_RIGVM_TYPE_INT, kOut, 0, {}},
                           {"ratio", AGES_RIGVM_TYPE_FLOAT, kOut, 0, {}},
                           {"execute", kExec, kOut, kBlock, {}},
                           {"completed", kExec, kOut, kBlock, {}}};
const PinDef kOncePins[] = {{"exec", kExec, kIn, 0, {}},
                            {"once", kExec, kOut, kBlock, {}},
                            {"completed", kExec, kOut, kBlock, {}}};
const PinDef kIfPins[] = {{"condition", AGES_RIGVM_TYPE_BOOL, kIn, 0, {}},
                          {"if_true", kAny, kIn, 0, {}},
                          {"if_false", kAny, kIn, 0, {}},
                          {"result", kAny, kOut, 0, {}}};
const PinDef kSelectPins[] = {{"index", AGES_RIGVM_TYPE_INT, kIn, 0, {}},
                              {"v0", kAny, kIn, 0, {}},
                              {"v1", kAny, kIn, 0, {}},
                              {"v2", kAny, kIn, 0, {}},
                              {"v3", kAny, kIn, 0, {}},
                              {"result", kAny, kOut, 0, {}}};

constexpr uint32_t kFlow = AGES_RIGVM_NODE_MUTABLE | AGES_RIGVM_NODE_CONTROL_FLOW;

#define PINS(a) a, static_cast<uint32_t>(sizeof(a) / sizeof(a[0]))
const NodeDef kNodes[] = {
    {"event.setup", "Events", AGES_RIGVM_NODE_EVENT, 0, PINS(kEventPins), nullptr},
    {"event.solve", "Events", AGES_RIGVM_NODE_EVENT, 0, PINS(kEventPins), nullptr},
    {"event.named", "Events", AGES_RIGVM_NODE_EVENT, 0, PINS(kEventPins), nullptr},
    {"flow.sequence", "Flow", kFlow, 0, PINS(kSequencePins), sequence},
    {"flow.branch", "Flow", kFlow, 0, PINS(kBranchPins), branch},
    {"flow.switch", "Flow", kFlow, 0, PINS(kSwitchPins), switch_int},
    {"flow.for_loop", "Flow", kFlow | AGES_RIGVM_NODE_LOOP, 0, PINS(kForPins), for_loop},
    {"flow.run_once", "Flow", kFlow | AGES_RIGVM_NODE_STATEFUL, sizeof(RunOnceState), PINS(kOncePins), run_once},
    {"flow.if", "Flow", AGES_RIGVM_NODE_GENERIC, 0, PINS(kIfPins), if_value},
    {"flow.select", "Flow", AGES_RIGVM_NODE_GENERIC, 0, PINS(kSelectPins), select_value},
};
#undef PINS

}  // namespace

NodeTable flow_nodes()
{
    return NodeTable{kNodes, static_cast<uint32_t>(sizeof(kNodes) / sizeof(kNodes[0]))};
}

}  // namespace rigvm
}  // namespace ages
