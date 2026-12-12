# Custom: design (ages_custom, ages_customc)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **custom**: customizable characters. A character asset has parameters (hair style, body weight, shirt colour, tattoo, armour on/off); at run time the library generates merged meshes, textures and material parameters for one set of values. An offline compiler turns an authored node graph into the compiled **model** that the runtime executes.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`**, under `Engine/Plugins/Mutable/Source/`, fetched into the local UE 5.9.0 source tree. "Mutable" is an Epic product name: it appears in this document only to name source paths, never in our identifiers or UI.

| UE module | Size (bytes/32) | What it is | Where it goes |
|---|---|---|---|
| `MutableRuntime` | ~97k lines (about 12.7k of it block codecs in `Miro.cpp`) | bytecode VM over mesh, image and layout operations | `ages_custom` |
| `MutableTools` | ~64k lines | node graph → AST → optimiser → bytecode | `ages_customc` |
| `CustomizableObject` | ~32k lines | UObject data model, update queue, streaming | reference only; the Unity binding is ours |
| `CustomizableObjectEditor`, `MutableValidation` | ~150k lines | editor graphs and tests | not ported |

**How well the port map is checked.** The three source folders are fetched whole and every path below was checked against that tree. Read in detail only `Operations.h` (op list and argument structs), `FProgram` in `Model.h`, the public calls in `System.h`, the parameter and image-format enums, and the notices in `Miro.cpp`. What the table says other files do rests on their names and on that reading; each track confirms it when it opens the file. Later the same day the whole 5.9.0 source became available locally and every file name in §3 was checked against it: all exist (`ProgramCache.*` is `Internal/MuR/ProgramCache.h` plus `Private/MuR/ProgramCache.cpp`). both halves then read parts of `CodeRunner*.cpp` and the image and mesh kernels; `docs/SOURCES.md` says which of our files follow UE and which are our own simpler versions.

## 0. Decisions at a glance

1. **Two libraries.** `ages_custom` is the runtime and ships in players. `ages_customc` is the compiler, editor and tool builds only. They share the ported program format and the ported kernels as a static library, `ages_custom_ops`.
2. **The compiled model is an opaque asset blob** (`AGES_ASSET_CUSTOM_MODEL`) with the usual `ages_asset_header`. Its layout is internal and derived: `shared/epic/include/ages/epic/custom_program.h`. Hosts only store the bytes.
3. **The compiler's input is an API, not a file format.** The host builds a graph through `ages_customc` calls (nodes, values, links, source meshes and images). No untrusted source-graph parser exists.
4. **Our own serial scheduled VM.** UE runs operations on its task graph (`CodeRunnerTasked`). We keep the dependency stack of `CodeRunner` and drop tasking; kernels that are worth splitting fan out through `host->parallel_for`.
5. **Builds are resumable.** `build_step` runs operations until a time budget is spent, so a host can spread one character over frames or run it on a job.
6. **No engine objects.** UE's passthrough types (materials, textures, anim classes, physics assets) become 64-bit **host reference ids** that the model carries through unchanged.
7. **No texture block compression in M1.** Outputs are L8, RG8, RGB8 or RGBA8; the host compresses if it wants. BC1/3/4/5 follow in M2.
8. **No dependency on other systems.** `geom` and `anim` are not linked (ARCHITECTURE §1). Bone names are `ages_name_id` values, so a host can match them with `ages_anim` skeletons.

## 1. Milestones

| M | Runtime | Compiler | Unity |
|---|---|---|---|
| M1 | bool/int/float/colour parameters; conditional and switch; constant mesh and image; mesh merge, morph, remove-by-mask, clip with mesh, apply layout; layout merge, pack, remove blocks; image layer, layer colour, compose, multi-compose, swizzle, resize, mipmap, plain colour, invert, saturate, luminance, colour map, binarise, interpolate, crop, patch, pixel format; LOD and component assembly; states | the matching nodes; constant deduplication; constant folding | asset, instance component, graph editor for those nodes, preview |
| M2 | BC1/3/4/5; clip by morph plane; clip by UV mask; image transform, displace, grow maps, raster mesh and projected decals; texture parameters; relevant-parameter queries; cached results between updates of one instance; rom streaming from the model blob | logic and semantic optimisers; image tail mips and rom splitting | projector gizmo, texture parameters, update scheduling over many instances |
| M3 | pose apply, shape bind and reshape, clip deform; physics bodies; multilayer projectors; curves | matching nodes, tables | table assets, profiles |

## 2. What is left out, and why

| Left out | Why |
|---|---|
| UObject data model, `CustomizableObjectSystem`, Slate and the editor graph | Engine glue. The Unity binding and editor are ours. |
| Task-graph execution (`CodeRunnerTasked`, `MutableTaskGraph`) | Libraries own no threads (ARCHITECTURE §4). |
| External operations (`ExternalOperationProvider`, `*_EXTERNAL`) | Host plug-in code inside the VM. Not needed by M1–M3. |
| Anim classes, extension data, instanced structs, string operations, passthrough object loading | UE object types. Replaced by host reference ids. |
| Cloth simulation data | Belongs to the `cloth` system. Render meshes of cloth still merge. |
| ASTC encode and decode | Hosts compress natively. The ASTC code in `Miro.cpp` derives from third-party work we then need not carry. |
| Primitive-expression (SDF) clipping | Late UE addition; revisit after M3. |

**Third-party code inside the modules.** No `.tps` files. `BlockCompression/Miro/Miro.cpp` embeds adaptations of BCDec (MIT), stb (MIT), ASTCRT (BSD-3-Clause) and astc_dec (Apache-2.0). A track that ports a BC routine copies that routine's notice into the derived file and records it in `docs/SOURCES.md`.

## 3. Port map

Paths relative to `Engine/Plugins/Mutable/Source/`. PORT = algorithm ported; ADAPT = restructured; OWN = our code.

### 3.1 Runtime core

| UE source | Decision | Notes |
|---|---|---|
| `MutableRuntime/Internal/MuR/Operations.h`, `Private/MuR/Operations.cpp` | ADAPT | Op list and argument structs, renamed, engine ops removed: `custom_program.h`. |
| `Internal/MuR/Model.h`, `Private/MuR/Model.cpp`, `Serialisation.*` | ADAPT | `FProgram` becomes the sectioned model blob with full validation on load. |
| `Internal/MuR/Parameters.h`, `Private/MuR/Parameters.cpp` | PORT | Parameter descriptions and values; multidimensional (ranged) values are M2. |
| `Private/MuR/CodeRunner*.{h,cpp}`, `System.cpp`, `ProgramCache.*` | ADAPT | Scheduled stack, execution index, per-address cache and reference counts. Serial and resumable. |
| `Private/MuR/Instance.cpp`, `Internal/MuR/Instance.h`, `LOD.h`, `ResourceID.*` | ADAPT | The generated result: components → LODs → surfaces → meshes, images, values. |
| `Internal/MuR/RomManager.*`, `ModelStreamableData.h` | ADAPT (M2) | Streaming through `host->read_file` or a retained blob. |
| `Internal/MuR/{Ptr,RefCounted,ManagedPointer,Memory*,Registry,Trace}.h` | OWN | `ages_core` allocator, handles and counters. |

### 3.2 Kernels

| UE source | Decision |
|---|---|
| `Image*.{h,cpp}`, `ImageDataStorage.*`, `ImageTypes.*`, `ImageRLE.*`, `ImageFormatUtils.*`, `ImageResizeUtils.*` | PORT |
| `OpImage*.{h,cpp}`, `Raster.h` | PORT (M1 list first) |
| `Mesh.{h,cpp}`, `MeshBufferSet.*`, `MeshBufferUtils.*`, `MeshPrivate.h`, `GeometryUtils.*`, `SparseIndexMap.h`, `Skeleton.*` | PORT |
| `OpMesh*.{h,cpp}` | PORT (M1 list first) |
| `Layout.{h,cpp}`, `OpLayout*.{h,cpp}` | PORT |
| `SkeletalMesh*.{h,cpp}`, `OpSkeletalMesh*` | ADAPT the merge and clamp-LOD logic only |
| `BlockCompression/Miro` (BC parts) | PORT (M2) |

Math, containers and parallel-for come from `native/portcore` (add what is missing there, as our own code).

### 3.3 Compiler

| UE source (`MutableTools/`) | Decision |
|---|---|
| `Internal/MuT/Node*.h`, `Private/MuT/Node*.cpp` | ADAPT: one tagged node table behind `ages_customc.h`, only the kinds of the current milestone |
| `AST.*`, `ASTOp*.{h,cpp}` | PORT the ops that exist in our program |
| `CodeGenerator*.{h,cpp}` | PORT, milestone by milestone |
| `CodeOptimiser*.{h,cpp}`, `Compiler.*` | PORT constant folding and deduplication (M1), logic and semantic passes (M2) |
| `DataPacker.*`, `ErrorLog.*`, `Table.*` | ADAPT (DataPacker M2, Table M3) |
| `UnrealPixelFormatOverride.*`, `DeterministicRequests.*` | SKIP |

## 4. Folders

```
native/systems/custom/
  CMakeLists.txt                          C   ages_custom_ops (static) and ages_add_system(custom)
  include/ages/ages_custom.h              ours  public runtime ABI (MIT)
  shared/epic/include/ages/epic/
      custom_program.h                    ours  opcodes, op arguments, model blob layout (derived)
      custom_data.hpp                     ours  Image / Mesh / Layout and kernel signatures (derived)
  shared/epic/image/  mesh/  layout/      B     ported kernels (static lib ages_custom_ops)
  epic/                                   A     ported VM, parameters, model loader, instance
  src/                                    A     plugin, handles, tables, state blob (ours)
  tests/                                  C (per-area tests: test_<track>_*.cpp)
native/systems/customc/
  CMakeLists.txt                          C
  include/ages/ages_customc.h             ours  public compiler ABI (MIT)
  epic/                                   E     ported AST, generator, optimiser, writer
  src/                                    E     plugin and graph API (ours)
native/hosts/cli/scenarios_custom.c       C
Packages/com.twest.ages.custom/           D
```

`ages_custom_ops` sits in `shared/epic/`, which `ages_add_system`'s `epic/*` glob does not pick up, so each library links it exactly once.

## 5. C ABI

Headers: `ages_custom.h` and `ages_customc.h`. Both follow `ages_abi.h`'s layout rule and export one `ages_plugin_get`.

### 5.1 Runtime (`custom`)

| Group | Calls | Threading |
|---|---|---|
| config | `config_set` (memory budget, max parallel) | MAIN |
| models | `model_register`, `model_unregister`, `model_info`, `param_info`, `param_option`, `state_info` | MAIN (queries READ) |
| images from the host | `image_register`, `image_unregister` (texture parameters, M2) | MAIN |
| instances | `instance_create`, `instance_destroy`, `param_set`, `param_get`, `instance_reset` | MAIN |
| builds | `build_create`, `build_step`, `build_release` | create/release MAIN; step OBJECT |
| results | `build_info`, `component_info`, `surface_info`, `mesh_counts`, `mesh_copy`, `image_info`, `image_copy`, `surface_value_info` | READ |

A build snapshots the instance's parameter values at creation, so the host may keep editing while it runs. Each build owns its results until `build_release`. Different builds can step on different threads.

Failure is transactional: a failed or cancelled build has no results and leaves the instance unchanged.

Mesh output: positions, normals, tangents (`float[4]`), colours, up to 4 UV sets, 4 or 8 bone weights and indices per vertex, 32-bit indices, bone name ids with parents and bind poses (`ages_transform`), and morph-free geometry (morphs are applied during the build). Meshes are in the units and axes of the source meshes: the library converts nothing.

### 5.2 Compiler (`customc`)

`graph_create` → `node_add(kind)` → `node_set_*` / `node_connect` → `source_mesh_add` / `source_image_add` / `source_skeleton_add` → `compile` → `model_size` / `model_copy` and `diagnostic_count` / `diagnostic_get` (each names a node id). One graph may be compiled repeatedly. All calls are MAIN except `compile`, which is OBJECT on its graph.

### 5.3 State and hot-swap

`custom` state holds instances: model asset id, state index, parameter values (chunk `CINS`). Models and host images are re-registered by the host. Builds are not saved: a swap destroys them and their handles return `AGES_ERR_INVALID_HANDLE`, so the binding asks for new builds after `OnSwapped`. `customc` saves an empty state (graphs are rebuilt from the Unity asset).

### 5.4 Safety and determinism

Model blobs are untrusted: every section offset, count, op address, type and image or mesh size is validated at `model_register`, and the VM bounds execution by the op count. Kernels use `-ffp-contract=off` and `ages_core` maths; results should not depend on the worker count. The plugin does **not** claim `AGES_CAP_DETERMINISTIC` yet: claim it once the determinism test passes across both builds.

## 6. Unity binding and editor (`com.twest.ages.custom`)

Follows `docs/EDITOR-UX.md` and depends on `com.twest.ages` and `com.twest.ages.editor`.

**Assets and components**
- `CustomCharacterGraph` (`.agchar`, Graph Toolkit): nodes for components, LODs, surfaces, meshes, images, parameters and switches. A `ScriptedImporter` reads the referenced Unity meshes and textures, drives `ages_customc`, and produces the runtime asset as the main object.
- `CustomCharacterModel` (ScriptableObject): compiled bytes, parameter list, host reference table (materials by id), cook status.
- `CustomCharacter` (component): model, parameter values, state; creates `SkinnedMeshRenderer`s on a bone hierarchy.
- `CustomCharacterWorld`: update queue with a per-frame time budget; steps builds in jobs; uploads `Mesh` (advanced mesh API) and `Texture2D`; optional `Texture2D.Compress`.

**Editor**
- Inspector (`AgesInspector`) with a parameter panel generated from the model, state picker, randomise, and the build's time and memory.
- `Window/AGES/Custom Characters/Character Preview` (orbit preview and parameters) and `Window/AGES/Custom Characters/Character Debugger` (builds, timings, memory, library status).
- Scene gizmo and handles for projector parameters (M2).
- Validation with fix buttons: unreadable mesh or texture (fix: enable Read/Write), mismatched UV set, missing bone, graph errors mapped from compiler diagnostics to nodes.
- `Tools/AGES/Custom Characters/Validate All` and `Cook All`.

Material parameters map by name id to shader properties of the material that the host reference id names. Textures set on a surface carry the property name id.

## 7. Dependencies

`ages_core`, `native/portcore`, the loader. No other system. Unity: `com.twest.ages`, `com.twest.ages.editor`, Burst, Collections, Mathematics, Graph Toolkit (built in).

Licence: both libraries contain derived code, so the package ships `LICENSE-UnrealEngine-EULA.md`, `NOTICE.md`, the fork notice and the build gate of ARCHITECTURE §1a.

## 8. Tests and validator

- **Kernel tests** (B): small hand-made images and meshes with expected pixels and vertices per operation.
- **VM tests** (A): hand-assembled programs (test helper that writes a model blob): switches, conditionals, cache reuse, budgeted stepping gives the same result as one run.
- **Round trip** (E): graph → compile → register → build; golden hashes of meshes and images.
- **Robustness** (C): `fuzz_model` mutates valid blobs; state save/load; `ages_host_cli` scenario with a hot-swap between builds.
- **Determinism** (C): the same build with 1 and 8 workers gives the same hashes.
- **Unity validator** (D): `Tests/Editor` batch method printing `AGES-PASS`/`AGES-FAIL`: bindings layout dump, import a sample graph, build two parameter sets, compare vertex counts and texture hashes, hot-swap, `AgesEditorAudit` for the package, windows open.


## 9. Risks

| Risk | Mitigation |
|---|---|
| Size: the runtime and compiler are ~160k UE lines | Milestones by op; an op not yet ported fails the compile with a diagnostic, never silently. |
| UE's headers pull in engine types everywhere | `custom_data.hpp` fixes our types first; kernels are ported onto them. |
| Compiler and VM disagree on an op's arguments | One header, `custom_program.h`, with size asserts; both sides include it. |
| Memory peaks on 4k textures | Budget in `config_set`, reference-counted cache, mips skipped by `mips_to_skip`. |
| Authoring is most of the user's work | The Graph Toolkit editor is part of M1, not a later add-on. |
