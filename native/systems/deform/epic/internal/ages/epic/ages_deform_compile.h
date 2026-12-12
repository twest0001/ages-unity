// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusDeformer.cpp,
//           Engine/Plugins/Runtime/ComputeFramework/Source/ComputeFramework/Private/ComputeGraph.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Private to track A: what the graph passes hand to the HLSL assembler.
#pragma once

#include "src/internal/ages_deform_model.h"

namespace ages {
namespace deform {
namespace epic {

// ---- types and domains (domain.cpp) ------------------------------------------
bool type_is_valid(int32_t type);
uint32_t type_size(int32_t type);          // bytes in a structured buffer
const char* type_hlsl(int32_t type);       // "float3", "float3x4", ...
bool type_is_integer(int32_t type);
// "" is the singleton (count 0). Appends to program.expr_ops.
ages_result domain_parse(const char* text, uint32_t length, Array<ExprOp>& ops, ExprRange* out);
bool domain_equal(const Array<ExprOp>& ops, ExprRange a, ExprRange b);

// ---- data interface signatures (di_signatures.cpp) ---------------------------
struct DiFunction {
    const char* name;
    const char* ret;     // "void" for writes; "{T}" = the buffer's type
    const char* params;  // HLSL parameter list
    const char* args;    // names only, for forwarding
};
struct DiResource {
    const char* name;  // suffix after "{DI}_"
    int32_t source;    // AGES_DEFORM_BIND_*
    int32_t stream;    // AGES_DEFORM_STREAM_* for mesh streams
    uint32_t stride;   // 0 = the buffer's type size
};
struct DiConstant {
    const char* name;
    const char* type;  // HLSL type
    int32_t kind;      // ConstantKind
    uint32_t arg;
};
struct DiInfo {
    const char* template_name;
    const DiFunction* functions;
    uint32_t function_count;
    const DiResource* resources;
    uint32_t resource_count;
    const DiConstant* constants;
    uint32_t constant_count;
};
const DiInfo* di_info(int32_t di);  // null for an unknown interface
const DiFunction* di_find(const DiInfo& info, const char* name, uint32_t length);

// ---- kernel description (compile.cpp -> hlsl_assemble.cpp) -------------------
enum SourceKind : int32_t { SRC_NONE = 0, SRC_DI, SRC_BUFFER, SRC_VARIABLE, SRC_LITERAL };
struct Source {
    int32_t kind;
    uint32_t node;      // SRC_DI: desc node index
    uint32_t function;  // SRC_DI: pin index whose name is the function
    uint32_t index;     // buffer, variable or literal; SRC_DI MORPH/MASK: weight buffer
};
enum SinkKind : int32_t { SINK_DI = 1, SINK_BUFFER };
struct Sink {
    int32_t kind;
    uint32_t node;      // SINK_DI: desc node index
    uint32_t function;  // SINK_DI: pin index whose name is the function
    uint32_t buffer;    // SINK_BUFFER
    uint32_t atomic;    // AGES_DEFORM_PIN_ATOMIC_*
};
struct KernelPin {
    const char* name;  // not NUL-terminated
    uint32_t name_length;
    int32_t type;
    uint32_t is_output;
    uint32_t indexed;  // the pin has a non-singleton domain
    uint32_t id;  // host pin id, for diagnostics
    Source source;        // inputs
    uint32_t first_sink;  // outputs, into KernelSpec::sinks
    uint32_t sink_count;
};
struct KernelSpec {
    uint32_t node_id;  // host id
    const char* source;
    uint32_t source_length;
    uint32_t group_size;
    Array<KernelPin> pins;
    Array<Sink> sinks;
};

// Builds the kernel's HLSL, adds it to `program` unless an identical kernel
// exists, and appends the binds and constants of `dispatch`.
ages_result assemble_kernel(Host host, const ages_deform_graph_desc& desc, const KernelSpec& spec,
                            Program& program, ProgramDispatch& dispatch,
                            Array<ages_deform_diagnostic>& diagnostics);

// Adds a diagnostic; `detail` (not NUL-terminated) is appended to the message.
void diagnose(Array<ages_deform_diagnostic>& diagnostics, int32_t severity, int32_t code, uint32_t node_id,
              uint32_t pin_id, const char* message, const char* detail = nullptr, uint32_t detail_length = 0);

}  // namespace epic
}  // namespace deform
}  // namespace ages
