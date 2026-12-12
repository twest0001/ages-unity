// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Public/MetasoundVariableNodes.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Private/MetasoundVariableNodes.cpp
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Public/MetasoundVariable.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - TVariable and its data references are gone: the plan builder (src/plan.cpp)
//    resolves a variable to slots. As in 5.9, Get reads the value bound to Set's
//    input (or the variable's default if nothing sets it), so Get has no work to do.
//    Get Delayed reads the variable's delayed slot.
//  - Set copies its input into the delayed slot in post_execute (5.9
//    TVariable::CopyReferencedData). The plan builder passes that slot as the op's
//    one hidden output (null when nothing reads the delayed value).
//  - Reset: the runtime rewrites the delayed slot with the variable's default.
//  - The Set node's variable pass-through pins are gone (order edges replace them).
#include "epic/graph/variable_ops.hpp"

#include <string.h>

#include "ag/trigger.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

uint64_t no_state(const OpCreate&) { return 0; }
ages_result no_init(const OpCreate&, const OpContext&) { return AGES_OK; }
void no_execute(const OpContext&) {}

template <int32_t kType>
void set_post_execute(const OpContext& ctx)
{
    void* delayed = ctx.outputs[0];
    if (!delayed) return;
    const void* value = ctx.inputs[0];
    if constexpr ((kType & AGES_AG_TYPE_ARRAY) != 0) {
        const ArrayHeader* from = static_cast<const ArrayHeader*>(value);
        ArrayHeader* to = static_cast<ArrayHeader*>(delayed);
        to->count = from->count < to->capacity ? from->count : to->capacity;
        memcpy(to->data<uint8_t>(), from->data<uint8_t>(),
               (size_t)to->count * array_element_size(type_element(kType)));
    } else {
        memcpy(delayed, value, (size_t)slot_size(kType, 0, ctx.settings->block_frames));
    }
}

const OpVertex kIn_float[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_FLOAT, 0, 0, 0, 0}};
const OpVertex kOut_float[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_FLOAT, 0, 0, 0, 0}};
const OpDesc kSet_float = {"ages.var.set.float", "ages.var.set", "float", "Set Float", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_float, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_FLOAT>, nullptr};
const OpDesc kGet_float = {"ages.var.get.float", "ages.var.get", "float", "Get Float", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_float,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_float = {"ages.var.get_delayed.float", "ages.var.get_delayed", "float", "Get Delayed Float", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_float,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_int32[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_INT32, 0, 0, 0, 0}};
const OpVertex kOut_int32[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_INT32, 0, 0, 0, 0}};
const OpDesc kSet_int32 = {"ages.var.set.int32", "ages.var.set", "int32", "Set Int32", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_int32, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_INT32>, nullptr};
const OpDesc kGet_int32 = {"ages.var.get.int32", "ages.var.get", "int32", "Get Int32", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_int32,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_int32 = {"ages.var.get_delayed.int32", "ages.var.get_delayed", "int32", "Get Delayed Int32", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_int32,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_bool[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_BOOL, 0, 0, 0, 0}};
const OpVertex kOut_bool[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_BOOL, 0, 0, 0, 0}};
const OpDesc kSet_bool = {"ages.var.set.bool", "ages.var.set", "bool", "Set Bool", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_bool, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_BOOL>, nullptr};
const OpDesc kGet_bool = {"ages.var.get.bool", "ages.var.get", "bool", "Get Bool", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_bool,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_bool = {"ages.var.get_delayed.bool", "ages.var.get_delayed", "bool", "Get Delayed Bool", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_bool,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_time[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_TIME, 0, 0, 0, 0}};
const OpVertex kOut_time[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_TIME, 0, 0, 0, 0}};
const OpDesc kSet_time = {"ages.var.set.time", "ages.var.set", "time", "Set Time", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_time, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_TIME>, nullptr};
const OpDesc kGet_time = {"ages.var.get.time", "ages.var.get", "time", "Get Time", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_time,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_time = {"ages.var.get_delayed.time", "ages.var.get_delayed", "time", "Get Delayed Time", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_time,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_trigger[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_TRIGGER, 0, 0, 0, 0}};
const OpVertex kOut_trigger[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_TRIGGER, 0, 0, 0, 0}};
const OpDesc kSet_trigger = {"ages.var.set.trigger", "ages.var.set", "trigger", "Set Trigger", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_trigger, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_TRIGGER>, nullptr};
const OpDesc kGet_trigger = {"ages.var.get.trigger", "ages.var.get", "trigger", "Get Trigger", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_trigger,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_trigger = {"ages.var.get_delayed.trigger", "ages.var.get_delayed", "trigger", "Get Delayed Trigger", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_trigger,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_audio[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_AUDIO, 0, 0, 0, 0}};
const OpVertex kOut_audio[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_AUDIO, 0, 0, 0, 0}};
const OpDesc kSet_audio = {"ages.var.set.audio", "ages.var.set", "audio", "Set Audio", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_audio, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_AUDIO>, nullptr};
const OpDesc kGet_audio = {"ages.var.get.audio", "ages.var.get", "audio", "Get Audio", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_audio,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_audio = {"ages.var.get_delayed.audio", "ages.var.get_delayed", "audio", "Get Delayed Audio", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_audio,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_float_array[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_FLOAT | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpVertex kOut_float_array[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_FLOAT | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpDesc kSet_float_array = {"ages.var.set.float_array", "ages.var.set", "float_array", "Set Float Array", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_float_array, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_FLOAT | AGES_AG_TYPE_ARRAY>, nullptr};
const OpDesc kGet_float_array = {"ages.var.get.float_array", "ages.var.get", "float_array", "Get Float Array", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_float_array,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_float_array = {"ages.var.get_delayed.float_array", "ages.var.get_delayed", "float_array", "Get Delayed Float Array", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_float_array,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_int32_array[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_INT32 | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpVertex kOut_int32_array[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_INT32 | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpDesc kSet_int32_array = {"ages.var.set.int32_array", "ages.var.set", "int32_array", "Set Int32 Array", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_int32_array, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_INT32 | AGES_AG_TYPE_ARRAY>, nullptr};
const OpDesc kGet_int32_array = {"ages.var.get.int32_array", "ages.var.get", "int32_array", "Get Int32 Array", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_int32_array,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_int32_array = {"ages.var.get_delayed.int32_array", "ages.var.get_delayed", "int32_array", "Get Delayed Int32 Array", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_int32_array,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_bool_array[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_BOOL | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpVertex kOut_bool_array[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_BOOL | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpDesc kSet_bool_array = {"ages.var.set.bool_array", "ages.var.set", "bool_array", "Set Bool Array", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_bool_array, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_BOOL | AGES_AG_TYPE_ARRAY>, nullptr};
const OpDesc kGet_bool_array = {"ages.var.get.bool_array", "ages.var.get", "bool_array", "Get Bool Array", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_bool_array,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_bool_array = {"ages.var.get_delayed.bool_array", "ages.var.get_delayed", "bool_array", "Get Delayed Bool Array", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_bool_array,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

const OpVertex kIn_time_array[] = {{"Value", "Value", "The value to store", AGES_AG_TYPE_TIME | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpVertex kOut_time_array[] = {{"Value", "Value", "The variable's value", AGES_AG_TYPE_TIME | AGES_AG_TYPE_ARRAY, 0, 0, 0, 0}};
const OpDesc kSet_time_array = {"ages.var.set.time_array", "ages.var.set", "time_array", "Set Time Array", "Variables",
                        "Set variable on graph.", 1, 0, 1, 16, kIn_time_array, 1, 0, nullptr,
                        no_state, no_init, no_execute, nullptr, set_post_execute<AGES_AG_TYPE_TIME | AGES_AG_TYPE_ARRAY>, nullptr};
const OpDesc kGet_time_array = {"ages.var.get.time_array", "ages.var.get", "time_array", "Get Time Array", "Variables",
                        "Get variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_time_array,
                        no_state, no_init, no_execute, nullptr, nullptr, nullptr};
const OpDesc kDelayed_time_array = {"ages.var.get_delayed.time_array", "ages.var.get_delayed", "time_array", "Get Delayed Time Array", "Variables",
                            "Get a delayed variable's value from graph.", 1, 0, 1, 16, nullptr, 0, 1, kOut_time_array,
                            no_state, no_init, no_execute, nullptr, nullptr, nullptr};

} // namespace

const OpDesc* const g_variable_ops[] = {
    &kSet_float, &kGet_float, &kDelayed_float,
    &kSet_int32, &kGet_int32, &kDelayed_int32,
    &kSet_bool, &kGet_bool, &kDelayed_bool,
    &kSet_time, &kGet_time, &kDelayed_time,
    &kSet_trigger, &kGet_trigger, &kDelayed_trigger,
    &kSet_audio, &kGet_audio, &kDelayed_audio,
    &kSet_float_array, &kGet_float_array, &kDelayed_float_array,
    &kSet_int32_array, &kGet_int32_array, &kDelayed_int32_array,
    &kSet_bool_array, &kGet_bool_array, &kDelayed_bool_array,
    &kSet_time_array, &kGet_time_array, &kDelayed_time_array,
};
const uint32_t g_variable_op_count = sizeof g_variable_ops / sizeof g_variable_ops[0];

int32_t variable_op_role(const OpDesc& op, int32_t* out_type)
{
    for (uint32_t i = 0; i < g_variable_op_count; ++i) {
        if (g_variable_ops[i] != &op) continue;
        // The table holds (set, get, get_delayed) per type.
        const OpDesc& set = *g_variable_ops[i - i % 3];
        if (out_type) *out_type = set.inputs[0].type;
        return kVarSet + (int32_t)(i % 3);
    }
    return kVarNone;
}

} // namespace ag
} // namespace ages
