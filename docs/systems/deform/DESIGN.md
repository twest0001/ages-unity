# Mesh deformer: design (`ages_deform`)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **deform**. A graph of compute kernels that deforms meshes on the GPU: skinning, morphs, secondary motion, procedural deformation and tangent rebuild, authored as a node graph with HLSL kernels, in the style of UE 5.9's deformer graph and compute framework.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree:
- `Engine/Plugins/Animation/DeformerGraph` (`Source/OptimusCore`, `Source/OptimusSettings`, `Shaders`), about 49k lines;
- `Engine/Plugins/Runtime/ComputeFramework` (`Source/ComputeFramework`, `Source/ComputeDataInterface`, `Shaders`), about 11k lines.

No `.tps` third-party notices exist in either tree.

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Names | System id `deform`, C prefix `ages_deform_`, package `com.twest.ages.deform`, C# `Ages.Deform`, UI name **Mesh Deformer**. No Epic product names. |
| Library's job | The **graph compiler** (graph description in, HLSL text plus a program blob out), **mesh preprocessing** (GPU lookup streams), and the **frame planner** (which kernels, how many groups, which buffers, which constants). It never touches the GPU. |
| Engine's job | Compile the generated HLSL, own all buffers, run the dispatch list. |
| Cook time | Unity can't compile HLSL at run time, so graphs are cooked **in the editor**. The cook writes one `.compute` file per unique kernel and a program asset. Players load the program blob and the compiled shaders. |
| Dispatch | **Unified only**: one dispatch per kernel invocation per instance. No per-section invocation (Unity has no per-section bone maps). |
| Skinning | **Our own** linear blend and dual quaternion kernels and weight stream. Epic's GPU skinning includes are not read or ported (SCOPE-ALL §2.3). |
| Output | Kernels write position, normal and tangent into an engine vertex buffer through a byte-address buffer plus stride and offsets. URP materials work unchanged. |
| Matrices | `ages_deform_affine`, 12 floats: 3 rows by 4 columns, column vectors (`p' = M * (p,1)`). Used for bind poses and bones only. |
| Types | Our own small HLSL value type table (`AGES_DEFORM_TYPE_*`). |

## 1. What is ported

| UE source | What we take | Where it goes |
|---|---|---|
| `OptimusCore/Public/OptimusExpressionEvaluator.h`, `Private/OptimusExpressionEvaluator.cpp` | Parser and evaluator for data-domain expressions (`+ - * / % ** //`, negate, 19 functions; divide or modulo by zero gives 0) | `epic/src/expr.cpp` |
| `OptimusDataDomain.{h,cpp}`, `OptimusExecutionDomain.*` | Named dimensions, multipliers, expressions, compatibility rules | `epic/src/domain.cpp` |
| `OptimusDeformer.cpp` (`Compile`, `CompileNodeGraphToComputeGraphs`), `OptimusNodeGraph.cpp` (node collection, loop entry lookup, mutable-input test) | Terminal write nodes, backward walk and order, loop-body instancing, dead-kernel removal, setup/update split, copy-kernel insertion, edge building | `epic/src/compile.cpp` |
| `OptimusNode_ComputeKernelBase.cpp`, `OptimusNode_CustomComputeKernel.cpp`, `OptimusHelpers.cpp` (`GetCookedKernelSource`), `ComputeGraph.cpp` (`BuildKernelSource`, `ValidateGraph`) | Kernel HLSL assembly: data interface code, per-edge function shims, default stubs for unconnected pins, entry-point wrapper (`KERNEL`), thread index and group count | `epic/src/hlsl_assemble.cpp`, `epic/hlsl/` |
| `ComputeFramework/Shaders/Private/ComputeKernelCommon.ush` | The `DI_IMPL_*`, `KERNEL_EXTERN_*` and unique-name macros | `epic/hlsl/kernel_common.hlsl` |
| `DataInterfaces/OptimusDataInterface{DuplicateVertices,Connectivity,HalfEdge,MorphTarget,SkinWeightsAsVertexMask,RawBuffer}.cpp` and their `.ush` | Function sets, buffer layouts and the CPU builders of the lookup streams | `epic/src/topology.cpp`, `src/mesh.cpp`, `epic/hlsl/di_*.hlsl` |
| `DataInterfaces/OptimusDataInterface{SkinnedMesh,SkinnedMeshRead,SkinnedMeshWrite,SkinnedMeshExec,Skeleton,Scene,SceneComponent,Graph,CopyKernel,CustomComputeKernel}.cpp` | **Function names and signatures only**, so UE kernel source ports with few edits. Bodies are ours. | `epic/src/di_signatures.cpp` |
| `OptimusDeformerInstance.cpp` | Graph order, setup-once and trigger rules (behaviour only) | `src/runtime.cpp` (ours) |

**Read later:**
- Half-edge twins and head edges: `Engine/Source/Runtime/Engine/Private/Rendering/SkeletalMeshHalfEdgeBuffer.cpp`, ported to `epic/src/topology.cpp`. Neighbour lists: `BuildAdjacencyBuffer` in `OptimusDataInterfaceConnectivity.cpp`, ported there too.
- Duplicate vertices: the `{length, start}` layout follows `SkeletalMeshDuplicatedVerticesBuffer.h`. The overlap lists are our own (exact position, `src/mesh.cpp`); the engine takes them from its mesh build.
- Graph order: `OptimusDeformer.cpp` ("trigger graphs are always sandwiched between setup and update") and `OptimusDeformerInstance.cpp` (setup queued once, update every frame, triggers once). The planner is ours (`src/runtime.cpp`); there is no `epic/src/schedule.cpp`.
- `ComputeGraphWorker.cpp` and `ComputeGraphInstance.cpp` were not read: nothing is ported from them.

## 2. What is left out, and why

| Left out | Why |
|---|---|
| `OptimusEditor`, `EditableComputeGraphEditor`, `ComputeFrameworkEditor` | Slate and UObject editor code. We write a Graph Toolkit editor. |
| `OptimusDeveloper`, `OptimusScripting`, `Actions/*`, undo stack | UE editor and Python glue; Unity has its own Undo. |
| `ControlRig/RigUnit_Optimus` | No rig VM here. |
| RHI, RDG, shader maps, `ComputeKernelShaderCompilationManager`, derived data | The engine compiles and runs shaders. |
| `GpuSkinCommon.ush`, GPU skin cache, anything they pull in | Microsoft agreement (SCOPE-ALL §2.3). Our own skinning. |
| `DataInterfaceCloth` | No cloth system on main (row 6). |
| `DataInterfaceAdvancedSkeleton`, `AnimAttribute`, `SkinnedMeshVertexAttribute`, `DebugDraw`, geometry readback | Later milestones. v1 has no CPU readback of deformed vertices. |
| Function graphs and sub-graphs in the library | The host flattens them before cooking. |
| Per-section dispatch, async compute, shader permutations | Not needed for v1. |
| Cloned-vertex morph import and LOD selection | The Unity binding registers one mesh per LOD. |

## 3. Pipeline

```
.deformgraph (Graph Toolkit) ──importer──► ages_deform_graph_desc ──cook()──► diagnostics
                                                                          ├─► program blob (DeformerProgram asset)
                                                                          └─► HLSL per kernel ──► Generated/*.compute
Mesh ──mesh_register()──► lookup streams ──► GraphicsBuffers
per frame: bones (skin_matrices_range, RANGE) ──► frame_plan() ──► dispatch list ──► CommandBuffer
```

### 3.1 Graph model

- **Graphs:** setup (once, and after reset), update (every frame), triggered (when the host asks, by name id). A kernel in the update graph with no mutable input moves to setup.
- **Nodes:** kernel, data interface, constant, variable, resource (buffer; transient or persistent), loop entry and return. A loop body is instanced `loop_count` times.
- **Pins:** a value type plus a data domain: `""` (singleton), `Vertex`, `Triangle`, `Bone`, `UVChannel`, `Index0`, two named dimensions, or an expression such as `Vertex * 3`.
- **Cook errors** (each carries the node and pin id): cycle, type or domain mismatch, unknown dimension, bad expression, missing kernel entry, no connected output, limit exceeded.

### 3.2 Data interfaces (v1)

| Id | Functions | Backed by |
|---|---|---|
| `MESH` | `ReadNumVertices/Triangles/UVChannels`, `ReadIndexBuffer`, `ReadPosition`, `ReadTangentX/Z`, `ReadUV`, `ReadColor` | mesh streams (bind pose) |
| `SKIN` | `ReadNumBones`, `ReadBoneMatrix`, `ReadBoneWeight`, `ReadWeightedBoneMatrix` | influences stream, bone buffer (ours) |
| `MORPH` | `ReadDeltaPosition`, `ReadDeltaNormal` | morph streams, weight buffer |
| `MASK` | `ReadMask` (summed weight of a bone list; the host resolves names and expansion toward the root) | instance buffer built by the library |
| `DUPVERTS` | `ReadNumDuplicateVertices`, `ReadDuplicateVerticesStartAndLength`, `ReadDuplicateVertex` | mesh streams |
| `CONNECTIVITY` | `ReadNumConnectedVertices`, `ReadConnectedVertex` | mesh streams |
| `HALFEDGE` | `ReadEdge`, `ReadTwinEdge` | mesh streams |
| `BUFFER` | `ReadNumValues`, `ReadValue`, `ReadValueUAV`, `WriteValue`, `WriteAtomicAdd/Min/Max` | instance buffers |
| `OUTPUT` | `WritePosition`, `WriteTangentX/Z`, `WriteColor` | engine vertex buffer (ours) |
| `SCENE` | `ReadGameTime`, `ReadGameTimeDelta`, `ReadFrameNumber` | constants |
| `COMPONENT` | `ReadWorldTransform` | constants |

`ReadNumVertices` exists on every per-vertex interface.

### 3.3 Generated HLSL

- One self-contained file per unique kernel (deduplicated by hash). The host only adds its pragma line (`#pragma kernel <entry>`), so the text is engine-neutral.
- Order: notice header, common macros, struct declarations, one **flat** `cbuffer AgesDeformConstants` (no nested structs: Unity rejects them), resource declarations, data interface code, per-edge shims, default stubs, user source, entry point.
- **Every generated file carries the derived-file notice and Epic's copyright**, because the wrapper and macros are derived. Generated shaders are EULA code; the package README says so.
- HLSL templates live in `native/systems/deform/{hlsl,epic/hlsl}/` and are embedded into the library at build time, so a hot-swap also updates the templates (the next cook uses them).
- SM 5.0. `ByteAddressBuffer` for vertex output.

## 4. C ABI

The header is `native/systems/deform/include/ages/ages_deform.h`; it is the contract and this is a summary.

| Group | Calls | Thread |
|---|---|---|
| Cook | `cook`, `cooked_get_info`, `cooked_get_diagnostics`, `cooked_serialize`, `cooked_destroy` | MAIN |
| Programs | `program_register`, `program_unregister`, `program_get_info`, `program_get_kernel`, `program_get_bindings` | MAIN (gets: READ) |
| Meshes | `mesh_register`, `mesh_unregister`, `mesh_get_stream` | MAIN (get: READ) |
| Instances | `instance_create/destroy`, `instance_set_output_layout`, `instance_set_variables`, `instance_set_morph_weights`, `instance_set_mask`, `instance_set_transform`, `instance_trigger`, `instance_reset`, `instance_get_buffers`, `instance_get_buffer_data` | MAIN (gets: READ) |
| Frame | `skin_matrices_range`, `skin_reference_range` | RANGE |
| | `frame_plan`, `stats_get` | MAIN |

- Ids for programs and meshes are host-chosen 64-bit ids, so the host re-registers them after a hot-swap. Instances are handles and are part of the state.
- `frame_plan` fills caller arrays (dispatches, bindings, constant bytes). If one is too small it returns `AGES_ERR_BUFFER_TOO_SMALL` with the needed counts and changes nothing.
- Constant blocks are aligned to 256 bytes.

**State.** Chunks `INST` (instances: ids, variables, morph weights, transform, output layout, pending triggers, setup-done flag). Programs and meshes are not saved. Persistent GPU buffers stay in the engine across a swap.

**Hot-swap.** If a re-registered program's blob has a newer format, the library migrates it; if the new library emits different HLSL, nothing changes until the next cook.

**Untrusted input.** Program blobs and mesh data are bounds-checked and fuzzed. Index values, bone indices, counts and string offsets are validated before use.

## 5. Unity binding (`Packages/com.twest.ages.deform`)

| Piece | What it does |
|---|---|
| `Runtime/Generated/AgesDeform.g.cs` | Generated by `gen_bindings.py` |
| `DeformerProgramAsset` | Cooked blob bytes, `ComputeShader[]` by kernel index, variable names |
| `MeshDeformer` (component) | Program, mesh source, bones, variables, morph weights, output mode |
| `DeformerSystem` | Registers programs and meshes, owns GraphicsBuffers, schedules `skin_matrices_range`, calls `frame_plan`, records one CommandBuffer in `RenderPipelineManager.beginContextRendering` |
| Output mode **Replace** (default) | The component draws its own mesh copy through `MeshRenderer`; the vertex buffer has `GraphicsBuffer.Target.Raw`; bones come from the source `SkinnedMeshRenderer`, which is disabled |
| Output mode **After Unity skinning** | Reads and rewrites `SkinnedMeshRenderer.GetVertexBuffer()`; the graph does not skin |
| Bounds | Set from the mesh bounds plus a per-component padding |

Known v1 limits: no per-vertex motion vectors for deformed vertices, no CPU readback, collision meshes don't follow.

## 6. Editor tools (`docs/EDITOR-UX.md`)

| Tool | Content |
|---|---|
| **Deformer Graph** (`.deformgraph`, Graph Toolkit) | Kernel, data interface, constant, variable, resource and loop nodes; typed ports with domains; Setup, Update and Trigger graphs; cook diagnostics shown on nodes |
| **Kernel inspector** | HLSL source field, group size, execution domain, pin list; error lines from the compiler mapped through `#line` |
| **Importer** | Cooks on save, writes `Generated/<graph>/<kernel>.compute` and the program asset; stale files removed |
| `MeshDeformer` inspector | Program, bones, variables (typed fields), morph sliders, output mode, issue list with fixes (missing bones, mesh without Raw target, mismatched bone count) |
| **Window > AGES > Mesh Deformer > Debugger** | Instances; per-frame dispatch list with group counts; buffer sizes and memory; show generated HLSL; Log tab; hot-swap status |
| Scene overlay | Bounds and a vertex-mask heat view |
| Menus | `Assets/Create/AGES/Mesh Deformer/Deformer Graph` (templates: Skinning, Skinning + morphs + tangents, Jiggle), `GameObject/AGES/Mesh Deformer/…`, `Tools/AGES/Mesh Deformer/{Cook All, Validate All}` |

The Unity track writes `docs/systems/deform/EDITOR.md` before building the windows.

## 7. Dependencies on main

| Needs | Use |
|---|---|
| `ages_core`, loader, `ages_abi.h`/`ages_plugin.h`, `gen_bindings.py` | As every system |
| `com.twest.ages`, `com.twest.ages.editor` | Host services, `SystemHandle`, editor kit |
| `ages_anim` / `com.twest.ages.anim` | **Not required.** Bones arrive as affine matrices from any source. A later sample can feed them from AGES animation. |
| `ages_geom` | Not linked (systems never link each other). The small adjacency builders are in this library. |
| URP 17.7, Graph Toolkit | Unity package only |

## 8. Limits (also answered by `query`)

Mesh: 4M vertices, 1,024 bones, 8 influences, 256 morph targets. Graph: 512 nodes, 4,096 pins, 8,192 links, 32 loop count, 64 bindings per kernel, 64 KiB constants, 256 KiB source per kernel. 4,096 live instances.

## 9. Tests and validator

**Native (ctest, `ages_deform_*`):**
- `expr`: precedence, functions, divide by zero, error locations.
- `compile`: golden HLSL and dispatch order for skin, skin+morph, loop (N dispatches), copy-kernel insertion, setup/update split, every error code.
- `mesh`: duplicate vertices, connectivity, half-edge twins, influence packing, morph ranges on small hand-checked meshes.
- `plan`: group counts, buffer sizes from expressions, buffer-too-small leaves state, setup runs once, trigger once.
- `state`: save, load into a fresh context, plan gives the same bytes; schema variant.
- `fuzz`: program blob and mesh desc.
- `space`: no convention read affects results.
- CLI scenario `scenarios_deform.c`: cook, register, 100 instances, hot-swap every N frames.

**Shader check:** compile every generated golden file with DXC (the pinned DXC), after first proving a broken file fails.

**Unity validator** `Ages.Deform.Tests.DeformValidator.Run`, one batch run, `AGES-PASS`/`AGES-FAIL` lines:
`bindings.layout`, `cook.templates`, `shaders.compile` (per kernel and per API through `ShaderUtil.CompileComputeShaderVariant`; `GetComputeShaderMessages` is not enough), `gpu.skin_matches_reference` (readback against `skin_reference_range`, with a NaN sentinel in the output first), `gpu.morph`, `gpu.tangents`, `gpu.loop`, `hotswap`, `editor.audit`, `editor.windows`, `editor.undo`.

## 10. Licence and files

- Derived code only in `native/systems/deform/epic/`; each file has the AGES derived header and Epic's two notice lines. No MIT tag there.
- Our files (public header, `src/`, `hlsl/`, `tests/`, the whole Unity package) are MIT. The package ships `LICENSE-UnrealEngine-EULA.md`, the fork notice and the acceptance gate (ARCHITECTURE §1a), because its binary and generated shaders contain derived code.
- Ported files are recorded in `docs/SOURCES.md`.

## 11. Risks and open points

| Risk | Plan |
|---|---|
| Writing vertex buffers: stream layout differs per mesh and platform | The output layout is data (stride, offsets); the binding forces a float32 position/normal/tangent stream on its mesh copy |
| Dispatch timing against Unity's own GPU skinning in After mode | Validator checks it; Replace mode is the default and doesn't depend on it |
| Ported compile logic is tied to UObject pins | Port the rules and order onto flat arrays; golden tests pin behaviour |
| Generated shaders committed in user projects carry the EULA | Notice in every file and README |
| Patents | None known for this system (SCOPE-ALL lists none) |

## 12. Milestones

1. **M1:** cook a skinning graph to HLSL; mesh streams; plan; native tests.
2. **M2:** Unity Replace mode draws a skinned character from a hand-written graph asset.
3. **M3:** morphs, tangent rebuild (duplicate vertices), persistent buffers, loops, triggers.
4. **M4:** Graph Toolkit editor, debugger, templates, validator green.
