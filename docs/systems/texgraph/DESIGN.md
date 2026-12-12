# Texture graph: design (ages_texgraph)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **texgraph**. A node graph that generates textures on the GPU: noise, patterns, shapes, blends, filters, colour adjustments and height-derived maps. A graph exposes parameters, is baked to texture assets in the editor, and can be re-evaluated at runtime.

---

## 0. Decisions at a glance

1. **The library plans, the engine draws.** `ages_texgraph` is CPU only. It validates a graph, resolves sizes and formats, drops unused nodes, hashes node outputs, assigns pooled textures and returns an ordered list of **passes**. The binding creates textures and dispatches compute kernels. The library never holds a GPU handle (ARCHITECTURE §3).
2. **Kernels are engine-neutral HLSL** in the Unity package, with one generic constant layout for every kernel (§7). Kernels ported from UE go in `Shaders/EpicDerived/`; kernels we write go in `ShaderLibrary/`.
3. **The library is the single source of truth for node types** (as `audiograph` does for ops). Editors build their node menus from `op_info` / `op_pin`.
4. **A graph is a flat, pointer-free blob.** The C# compiler flattens subgraphs and writes it; the library validates every field.
5. **Incremental evaluation.** Each node output has a content hash. A parameter change re-runs only the nodes downstream of it; everything else is reused from the texture pool within a memory budget.
6. **Whole textures, tiled dispatch.** One texture per node output. Large outputs are split into dispatch tiles so evaluation can be spread over frames. UE splits the textures themselves into tiles; we don't (§3).
7. **Threads: MAIN and READ only.** Planning costs microseconds to a few milliseconds per graph; no RANGE phases, no ABI addition.
8. **UE's material nodes become a host pass.** The library schedules it; the engine renders a Unity material into the target.
9. **Hot-swap:** the state blob holds instances and their parameters. The texture pool is dropped and rebuilt (GPU mirrors are always dirty after a swap).

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Plugin, catalogue, graph blob, validation and diagnostics, instances, parameters, plan and pass list, resource pool |
| M2 | First kernels: constant, image import, gradient, checker, noise (value, Perlin, Worley), math, blend, levels, invert, grayscale. Unity executor and bake to texture asset |
| M3 | Filters: transform, warp, blur (separable), normal from height, gradient map, curve, HSV, shapes, bricks, edge detect, distance |
| M4 | Graph Toolkit editor, node thumbnails, preview window, debugger, runtime component, host material pass, samples |
| M5 | Ambient occlusion from height, height blend, slope blur, auto levels, batch export, quality polish |

---

## 2. Port map (UE 5.9.0 → AGES)

All paths are under `Engine/Plugins/TextureGraph` (plugin "1.0 Beta"). `Source/ThirdParty` is empty and there are no `.tps` files.

### 2.1 Modules

| Module | Files / lines | What AGES does with it |
|---|---|---|
| `Source/TextureGraphEngine` (Runtime) | 275 / 40,993 | Not ported. Job scheduler, blob/tile cache, device layer, FX materials. Its role (plan, hash, pool, tiles) is written new in `native/systems/texgraph/src` because AGES plans and Unity draws. |
| `Source/TextureGraph` (Runtime) | 140 / 19,215 | Node set and defaults taken as reference (`Public/Expressions/**/TG_Expression_*.h`). Graph, pin and signature classes are `UObject` code and are not ported. |
| `Source/TextureGraphEditor` (Editor) | 105 / 20,392 | Not ported (Slate). Replaced by Unity windows (§10.2). |
| `Source/TextureGraphInsight`, `...InsightEditor` | 32 / 6,380 | Not ported. A small plan debugger window covers the need. |

Plugin dependencies (ProceduralMeshComponent, Synthesis, Mutable, RenderDocPlugin, ImageWidgets) are all unused by what AGES keeps.

### 2.2 Node coverage

| UE expression (`Public/Expressions/`) | AGES op | Source of the maths |
|---|---|---|
| `Maths/Blend` | `blend` | UE modes ported (Normal, Add, Subtract, Multiply, Divide, Difference, Max=Lighten, Min=Darken, Step, Overlay; Ignore Alpha, Clamp). Screen, soft light, hard light, dodge, burn are ours. `Distort` (returns 0 in 5.9) left out. |
| `Filter/Levels` (Low, Mid, High, OutLow, OutHigh) | `levels` | ported. Auto levels left out (needs a histogram readback). |
| `Filter/Brightness` | `brightness_contrast` | ported |
| `Filter/Warp` (Directional) | `warp` | ported. Normal and Sine variants left out. |
| `Filter/EdgeDetect` | `edge_detect` | ported (Sobel times centre colour); `strength` is ours |
| `Adjustment/NormalFromHeightMap` | `normal_from_height` | ported; green-channel switch is ours |
| `Maths/Maths_OneInput`, `_TwoInputs`, `_ThreeInputs`, `Invert`, `Clamp` | `math`, `lerp`, `remap`, `invert` | `math` divide keeps UE's `b + 0.0001`; the rest are one-line HLSL intrinsics written in our own files. Trigonometry, log/exp, dot and cross left out of v1. |
| `Filter/Threshold`, `Color/Grayscale` | `threshold`, `grayscale` | our own (BT.709 luma, same result as UE with softness 0) |
| `Color/HSV` | `hsv` | our own: hue shift, not UE's hue multiply |
| `Channel/ChannelCombiner`, `ChannelSplitter` | `channel_combine`, `channel_extract` | our own |
| `Filter/Blur` | `blur`, `directional_blur` | our own: separable gaussian (UE's is a 2D pass with fixed sigma) |
| `Procedural/Noise` (Simplex, Perlin, Worley1–3) | `noise` (value, perlin, worley) | our own. `Shaders/Noise/*.ush` is not ported: the simplex file is adapted from a third-party public-domain implementation. |
| `Procedural/Shape` (8 shapes) | `shape` (disc, box, polygon, ring) | our own. `SignedDistanceFunction.ush` credits third-party reference code, so it is not ported. |
| `Procedural/Gradient`, `Pattern`, `Transform` | `gradient`, `checker`, `bricks`, `stripes`, `transform` | our own, smaller parameter sets |
| `Input/*`, `Output/TG_Expression_Output` | `constant`, `image`, `host_material`, graph parameters and outputs | AGES data model (§5) |

### 2.3 Shader files ported

`Shaders/Expressions/Expression_{Blend,Levels,Brightness,Warp,EdgeDetect,NormalFromHeightMap}.usf` and the brightness/contrast function of `Shaders/ShaderUtil.ush`, into `Packages/com.twest.ages.texgraph/Shaders/EpicDerived/` (listed in `docs/SOURCES.md`).

## 3. Left out, and why

| Left out | Why |
|---|---|
| Editor modules, Slate graph editor, UE asset factories | UObject/Slate; replaced by Graph Toolkit and UI Toolkit (§10) |
| Material expression (renders a UE material) | UE's material compiler. Replaced by a host pass that renders a Unity material |
| Job system, devices, RHI submission, async mip and histogram services | Bound to UE's task graph and RHI. Our planner (§6) is simpler and engine-neutral |
| Tiled blobs (textures stored as tiles) | Unity compute reads whole textures; tiling only the dispatch keeps filters correct without borders. Cost: peak memory for 8k graphs; the pool budget reports it |
| Blueprint nodes and runtime Blueprint API | Replaced by a C# API |
| Mesh-input and baking-from-geometry nodes, if present | Needs the mesh pipeline; a later milestone with `geom` |
| Epic sample content | Not licensed as code; never shipped |
| CPU pixel evaluation | Kernels exist once, in HLSL. A headless host without a GPU gets plans, not pixels |

---

## 4. Folders

```
native/systems/texgraph/
  CMakeLists.txt                       A
  include/ages/ages_texgraph.h         ours (public contract, our code, MIT)
  src/                                 A   plugin, catalogue, blob, graph, planner, pool, state
  epic/                                A   ported CPU rules (only once §2 is verified)
  epic/internal/ages/epic/             A   internal declarations of the ported rules
  tests/                               C   ctests
native/hosts/cli/scenarios_texgraph.c  C
native/tests/headers/check_texgraph_headers.sh   C
scripts/check_texgraph_kernels.sh      B   DXC compile of every kernel
Packages/com.twest.ages.texgraph/
  Runtime/Generated/AgesTexgraph.g.cs  generated (gen_bindings.py; namespace Ages.Texgraph)
  Runtime/  Editor/  Tests/            D
  ShaderLibrary/                       B   our bindings, common code and our own kernels
  Shaders/EpicDerived/                 B   ported kernels only
  Shaders/Unity/                       B   .compute adapters (ours)
  Samples~/  Documentation~/           D
```

---

## 5. Data model

### 5.1 Objects

| Object | Id | In state blob |
|---|---|---|
| Graph (blob) | host-chosen `uint64` | no |
| External image (descriptor only) | host-chosen `uint64` | no |
| Instance (graph + parameter values + seed + size override) | `ages_tg_instance` handle | yes |
| Plan (at most one open per context) | serial number | no |
| Pooled resource (a texture slot) | `uint32` id | no |

### 5.2 Graph blob

Header, then `node_def[]`, `binding_def[]`, `param_def[]`, `output_def[]`, `literal_def[]`, data bytes, strings; each section 8-byte aligned. Exact layouts are in `ages_texgraph.h`. A node's bindings follow its op's input and parameter pins in catalogue order; a binding is the pin default, an edge from another node, a literal, or a graph parameter. `content_hash` is FNV-1a 64 over everything after the header.

### 5.3 Node catalogue (v1)

| Category | Ops (`ages.tg.…`) |
|---|---|
| Input | `constant`, `image`, `host_material`, `gradient_ramp` |
| Generators | `noise` (value, Perlin, Worley; octaves), `gradient` (linear, radial, angular), `checker`, `bricks`, `stripes`, `shape` (disc, box, polygon, ring) |
| Math | `math` (add, subtract, multiply, divide, min, max, power, difference, abs, one-minus, sqrt, frac, step, smoothstep), `lerp`, `remap` |
| Colour | `blend` (normal, add, subtract, multiply, divide, screen, overlay, soft light, hard light, dodge, burn, darken, lighten, difference), `levels`, `curve_adjust`, `brightness_contrast`, `hsv`, `invert`, `grayscale`, `threshold`, `gradient_map` |
| Channels | `channel_extract`, `channel_combine` |
| Filters | `transform`, `warp`, `blur`, `directional_blur`, `sharpen`, `edge_detect`, `distance`, `normal_from_height` |
| M5 | `ao_from_height`, `height_blend`, `slope_blur`, `auto_levels` |

Every generator is periodic over the unit square, so its output tiles seamlessly. Filters sample with wrap addressing by default.

### 5.4 Sizes and formats

- Sizes are powers of two from 4 to 8192 per axis. A node's size is the graph's default, its first image input's size plus a log2 bias, or absolute.
- Formats: R8, RG8, RGBA8, R16F, RG16F, RGBA16F, R32F, RGBA32F. "Auto" takes one or four channels from the op's channel rule (gray, colour, same as input, widest input) and the precision from the graph's default format, 16-bit float if that is also auto.
- All values are linear. sRGB, normal-map and compression choices are **output flags** that the binding applies when it bakes.

---

## 6. Planning and evaluation

`plan_begin(instance, request)`:

1. Mark the nodes needed by the requested outputs and preview nodes. Everything else is skipped.
2. Resolve, in topological order: size, format, parameter values (literal, graph parameter or default, clamped to the pin range), and a 64-bit content hash over (op kind, op version, parameter values, size, format, seed (noise and material nodes only), input hashes, external image content versions).
3. Reuse any pooled resource whose committed hash matches. Otherwise assign a free or new resource, evicting least recently used entries when over budget, never one this plan still reads.
4. Emit, in order: resource operations (create, destroy), then passes. A multi-pass op (blur, distance, auto levels) emits several passes with transient resources. Outputs larger than the tile size emit one pass per tile.
5. If the plan cannot fit the budget even after eviction, return `AGES_TG_ERR_BUDGET` and change nothing.

The host executes passes in order, as many per frame as it likes, calls `plan_commit(passes_done)` and then `plan_end`. A resource becomes reusable only when all its producing passes are committed. `plan_end` with the cancel flag drops what was not committed. A second `plan_begin` before `plan_end` returns `AGES_TG_ERR_PLAN_OPEN`.

Parameter changes during an open plan apply to the next plan. Results never depend on how the passes were spread over frames.

---

## 7. Kernel contract (HLSL)

One layout for every kernel, so the library packs constants without per-kernel code:

```
cbuffer AgesTg {
    float4 _TgSize;              // width, height, 1/width, 1/height of the full output
    uint4  _TgTile;              // x, y, width, height of this dispatch
    uint4  _TgInfo;              // seed, input masks (constant, single-channel), variant, pass index
    float4 _TgConst[8];          // value of input k when bit k of the mask is set
    float4 _TgParam[16];         // parameter pins in catalogue order; ints and bools via asuint(x)
};
Texture2D<float4> _TgIn0 … _TgIn7;
RWTexture2D<float4> _TgOut;
```

- The pass names its kernel by `kernel_id = ages_name_id("tg_<name>")`. The binding keeps a table from id to compute kernel, and the validator checks that every catalogue kernel is in it.
- `uv = (pixel + 0.5) * _TgSize.zw`. A kernel never depends on the tile rect except to offset `SV_DispatchThreadID`.
- Image inputs are read through `AGES_TG_SAMPLE(k, uv)`, which returns the constant when the mask bit is set. A scalar can therefore feed any image pin.
- No engine macros in `ShaderLibrary/` or `EpicDerived/`; resources come through the binding macros in `ages_tg_bindings.hlsl`. HLSL 2018, SM 5.0, no wave ops.

---

## 8. C ABI

`native/systems/texgraph/include/ages/ages_texgraph.h`, prefix `ages_tg_`, plugin name `texgraph`, API 1.0, state schema 1. Capabilities: `STATE_SAVE`, `DETERMINISTIC` (plans and hashes are bit-identical; GPU pixels are not).

| Group | Functions |
|---|---|
| Catalogue (READ) | `op_count`, `op_info`, `op_pin`, `enum_entries` |
| Graphs | `graph_diagnose`, `graph_register`, `graph_unregister`, `graph_info`, `graph_params`, `graph_outputs` |
| Images | `image_register`, `image_unregister` |
| Instances | `instance_create`, `instance_destroy`, `instance_set_params`, `instance_set_size`, `instance_info`, `instance_params` |
| Plans | `plan_begin`, `plan_resource_ops`, `plan_passes`, `plan_data`, `plan_outputs`, `plan_commit`, `plan_end` |
| Pool | `cache_set_budget`, `cache_info`, `cache_invalidate` |

---

## 9. State and hot-swap

Chunks: `TGCF` (budget, tile size), `TGIN` (instances: handle, graph id, user, seed, size override, parameter values by name id). Parameters are stored by name id so a graph edit between save and load keeps matching values. Graphs and images are re-registered by the host before `state_load`. An open plan and the whole pool are dropped; the binding releases its textures when the generation changes and plans again. The blob is untrusted and fuzzed.

---

## 10. Unity binding and editor (package `com.twest.ages.texgraph`)

Follows `docs/EDITOR-UX.md`; depends on `com.twest.ages` and `com.twest.ages.editor`. Unity 6000.7.0f1, URP not required (compute only; materials in the host pass use whatever pipeline the project has).

### 10.1 Runtime

| Type | Role |
|---|---|
| `TextureGraphAsset` (ScriptableObject) | Nodes, parameters, outputs and the kernels a player needs; compiles to the blob. A cooked blob and baked sub-assets are later work |
| `AgesTextureGraph` (component) | An instance: parameter overrides, target renderer and material properties, evaluate on enable or on change, passes per frame |
| `TextureGraphSystem` | `SystemHandle`, graph and image registration, swap handling |
| `TextureGraphExecutor` | Runs resource ops and passes (immediate dispatches); owns the `RenderTexture`s; immediate or time-sliced |
| `TextureGraphBuilder` | Code authoring: builds the blob without the editor (samples, tests, runtime generation) |

### 10.2 Editor

Written so far: the Graph Toolkit editor (`.agtg` document, node classes generated from the catalog, importer with optional baking, importer inspector with a regenerate fix, sample graph), the asset inspector (diagnostics, Bake to PNG), the component inspector (parameter controls), simple Preview, Export and Debugger windows, Validate All, Create Sample Graph and the validator. Still to do: node thumbnails, subgraphs, preview modes in the Preview window (§12). The rest of this table is the plan.

Graph Toolkit specifics: ports hold images, numbers, vectors, colors, enums, textures and materials; gradients and curves cannot be port values, so they are text options (`ValueText`). Parameters are Input blackboard variables; each Texture Output node is one named output; the importer builds a `TextureGraphAsset`, so the runtime, the export window and the component need no changes. Node classes are generated by `OpNodeGenerator` (`Tools/AGES/Texture Graph/Regenerate Node Classes`) because ports and enums come from the library; a test fails when the generated file is stale.

| Tool | Where | Content |
|---|---|---|
| Graph editor (Graph Toolkit, extension `.agtg`) | `Assets/Create/AGES/Texture Graph/Texture Graph` | Nodes from the catalogue, typed ports, per-node thumbnail (`NodeView<T>`), library diagnostics on nodes, toolbar Cook / Bake / Preview |
| Importer | `.agtg` | Compiles to blob, runs `graph_diagnose`, makes `AgesTextureGraphAsset` the main object; bakes outputs as `Texture2D` sub-assets when enabled |
| Inspector | the asset and the component | Parameters (sliders, colours, gradients), outputs, cook status, preview pane |
| Preview window | `Window/AGES/Texture Graph/Preview` | Output or selected node, channel toggles, 3×3 tiling view, lit material preview, size override |
| Export window | `Window/AGES/Texture Graph/Export` | Batch bake to PNG/EXR with import settings (sRGB, normal map, compression, mips), cancellable background task |
| Debugger | `Window/AGES/Texture Graph/Evaluation Debugger` | Passes of the last plan, reused against recomputed nodes, pool memory, timings, library status, log |
| Command | `Tools/AGES/Texture Graph/Validate All` | Diagnoses every graph asset |

Validation with fixes: cycle, type mismatch (offer a `grayscale` or `channel_combine` node), missing image, unconnected output, size above the platform limit, estimated memory above budget, normal-map output with sRGB set (clear it).

---

## 11. Dependencies

On `main`: native core and loader (`ages_core` containers, CRC-32), the CLI host, `scripts/{build,test_native,check_unloadable,gen_bindings}`, `com.twest.ages` (binding core), `com.twest.ages.editor` (`Ages.EditorKit`). No link dependency on another system. Later: `geom` for mesh bakes. The noise kernels are written for this package; `sky`'s generators and `pcg`'s noise are not shared across packages.

---

## 12. Tests and validator

**Native (ctest `ages_texgraph_test_*`, no GPU):** `catalog` (pin limits, ids, ranges), `diagnose` (cycle, type, unknown op), `plan` (order and cache, tiles, multi-pass, lifecycle, budget), `state` (round trip, damaged blobs), `incremental` (downstream-only re-run, size and format propagation, eviction, determinism), `fuzz_blob`.

**CLI scenario `texgraph`:** replans three instances while changing sizes, and traces output sizes and formats (and the pass count of forced plans) so a run with swaps matches one without.

**Unity validator** (`Ages.Texgraph.Tests.TextureGraphValidation.Run`, prints `AGES-PASS`/`AGES-FAIL`): every kernel compiles; `constant` through `invert` and `grayscale`, checker texels and eight blend modes are read back, and a plan run one pass at a time must equal one run at once. **EditMode tests** (`Ages.Texgraph.Tests.EditMode`, 14 tests): generated classes match the library and cover every op, enum pins, the sample `.agtg` imports, parameters and connections reach the asset, diagnostics for missing and duplicate outputs and bad gradient text, texture ports survive saving, gradient and curve text, bake to sub-assets with pixel checks, and the existing validator. Still to add: struct layouts, gradient texels, seamless generators, blur mean, normal from a ramp, reload and swap, window audit.

---

## 13. Legal

- Ported code only in `native/systems/texgraph/epic/` and `Packages/com.twest.ages.texgraph/Shaders/EpicDerived/`, with the derived-file header and Epic's notices (ARCHITECTURE §1a). Everything else is MIT.
- `docs/SOURCES.md` lists every ported file.
- No Epic product names in code or UI. "Texture graph" is a plain description.
- Third-party: the plugin has no `.tps` file and an empty `Source/ThirdParty`. Its noise and signed-distance shaders credit outside reference code and are not ported (§2.2). No GPL/LGPL.
- No patent risk identified for the planned kernels (standard published image operations).

---

## 14. Open questions

1. Everything in §2 (verification).
2. Whether UE's node parameter defaults should be matched exactly or only in range and meaning (default: match exactly where we port the node).
3. Whether `.agtg` graphs may be built at player runtime from `TextureGraphBuilder` on all platforms (compute support is the limit, not the library).
