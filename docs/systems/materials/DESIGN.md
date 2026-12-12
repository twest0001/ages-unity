# Materials: design (ages_materials)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **materials** (`docs/dev/SCOPE-ALL.md` row 44, there called "layered materials", `layermat`). Layered BSDF materials, material layers and blends, and material instances, in the style of UE 5.9's material system, for URP.

| Contract | Who | What it is |
|---|---|---|
| `native/systems/materials/include/ages/ages_materials.h` | public ABI (our code, MIT) | Function table, layer / blend / material descriptions, instances, compile results, the GPU parameter-block structs shared with HLSL |
| `native/systems/materials/include/ages/materials/ir.hpp` | internal C++ seam (our code, MIT) | The compiled-material IR that the core (track A) produces and the HLSL generator (track B) reads |
| `Packages/com.twest.ages.materials/ShaderLibrary/ages_mat_contract.hlsl` | HLSL seam (our code, MIT) | Structs, host macros and entry points between the URP template (track D) and the shader library (track B) |

## 0. Decisions at a glance

1. **Our own material model, built from slabs and operators.** A material is a stack of layers. Each layer is a *slab* (one BSDF with its attributes). Each step of the stack combines the result so far with the next layer using one operator: **blend** (mix attributes, still one BSDF: UE's material layer blend), **horizontal** (two BSDFs side by side, by coverage), **vertical** (a BSDF on top, attenuating what is below) or **add**. A layer may itself be another material, which gives a tree.
2. **Not a node-graph editor.** Shader Graph already does arbitrary maths. UE's material graph compiler is bound to its editor and is not ported. We offer layers, blends, operators and parameters. A Shader Graph hook for a custom layer is a later milestone.
3. **Static topology, dynamic parameters**, as with UE material instances. The library turns a material into a *topology* (what the shader must do) and a *parameter block* (the numbers). Parameter edits never recompile a shader. Equal topologies share one shader.
4. **The library generates HLSL text** for a topology. It is engine-neutral: it calls our HLSL library and knows nothing about URP. The Unity binding wraps it in a `.shader` template with the URP passes. Same topology gives byte-identical text.
5. **A closure budget** (1, 2, 4 or 8 BSDFs per pixel, a quality setting). Over budget, the library folds operators into attribute blends, from the bottom of the stack up, and reports it. This stands in for UE's per-pixel byte budget and simplification.
6. **Forward lit only.** URP's GBuffer cannot hold several BSDFs, so generated shaders use the forward pass (`UniversalForwardOnly` under Deferred).
7. **CPU work is tiny and event-driven.** MAIN and READ calls only; no RANGE or AUDIO entries; no threads.
8. **GPU resources are the engine's.** One global structured buffer of `float4` holds every instance's parameter block; each Unity material carries only its base offset, so the SRP Batcher keeps working.

## 1. Scope and milestones

| M | Content | Tracks |
|---|---|---|
| M1 | Layer, blend and material documents; instances and overrides; compile to IR with budget; parameter block; hot-swap state; HLSL generation for 1 slab + blend layers; URP shader with main and additional lights, shadows, ambient | A, B, C, D |
| M2 | Horizontal, vertical and add operators; sub-materials; clear coat and coated-metal presets; anisotropy, second roughness lobe, fuzz | A, B, D |
| M3 | Thin film, wrap-lighting subsurface from mean free path and thickness, energy-compensation lookup, normal / height / slope blend masks | B, D |
| M4 (later) | Glints, specular profiles, eye and toon slabs, Shader Graph custom layer, decals | — |

Out of scope: UE's material graph, material expressions and translator; hair (row 18 `hair`), water (row 20), volumetric materials (`sky`, row 38); light functions; post-process and UI material domains; path tracing; Nanite or virtual-geometry integration (v1 shaders are ordinary mesh shaders; `com.twest.virtualgeometry` is not supported); mobile-specific paths.

## 2. What comes from UE 5.9, and what is left out

> **Verification.** Paths were checked against the local UE 5.9.0 source (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`). "Read" means the functions named were read; "listed" means only that the file exists.

| UE 5.9 source (under `Engine/`) | Checked | Decision |
|---|---|---|
| `Shaders/Private/BRDF.ush` | read | **PORTED** (`ages_mat_brdf_terms.hlsl`): GGX (isotropic, anisotropic), joint Smith visibility, Schlick with F90, anisotropic roughness and bent normal, the Lazarov environment BRDF approximation, Charlie D and Ashikhmin visibility. Skipped: sheen LTC (needs its texture), preintegrated tables, the other diffuse models |
| `Shaders/Private/ShadingCommon.ush` | read | **PORTED**: vertical-layering coverage, IOR to F0, specular to F0 |
| `Shaders/Private/ParticipatingMediaCommon.ush` | read | **PORTED**: Beer-Lambert slab transmittance. **SKIP**: the volume albedo LUTs |
| `Shaders/Private/ThinFilmBSDF.ush` | read | **PORTED** (`ages_mat_thinfilm.hlsl`), dielectric base |
| `Shaders/Private/Substrate/Substrate.ush` | read in part | **PORTED**: coverage-weighted normal mix of horizontal parameter blending, thin-film F0/F90 fit. **PORTED** (`ages_mat_coat_blend.hlsl`): vertical parameter blending for budget folds, and the refracted view angle. **LATER**: F90 baking, haziness |
| `Shaders/Private/Substrate/SubstrateTree.ush` | read in part | **ADAPT** (our generator): coverage and throughput rules per operator. **LATER**: rough refraction (the top layer widening the roughness below it) |
| `Shaders/Private/Substrate/SubstrateEvaluation.ush` | read in part | **ADAPT** (our `ages_mat_lighting.hlsl`): fuzz over the base. Area lights, LTC sheen, glints, profiles are not ported |
| `Shaders/Private/ShadingEnergyConservation*.ush` | listed | **LATER** (M3): needs lookup data from our own tool |
| `Shaders/Private/ShadingModels.ush`, `Substrate/SubstrateLegacyConversion.ush` | listed | **OWN**: the metalness conversion is the usual one, written by us |
| `Shaders/Private/Substrate/Glint/` | listed | **LATER** (M4). `GlintThirdParty.ush` has its own licence file and is never ported |
| `Shaders/Private/Substrate/` tile, export, deferred and forward lighting passes | listed | **SKIP**: bound to UE's renderer. URP provides the light loop |
| `Source/Runtime/Renderer/Private/Substrate/` | listed | **SKIP**: pass setup, rough refraction, visualisation |
| `Source/Runtime/Engine/Private/Materials/` (translators, `SubstrateMaterial.cpp`, `MaterialExpressionSubstrate.cpp`, `MaterialExpressionLayerStack.cpp`) | listed | **OWN**: our compiler (§3) is written from this design |
| `Source/Runtime/Engine/Public/Materials/` layer headers (`MaterialLayersFunctions.h` and the layer and blend functions) | listed | **OWN**: the data model is re-expressed in our documents; no code taken |

Rules for anything ported: HLSL goes only in `Packages/com.twest.ages.materials/Shaders/EpicDerived/`, C or C++ only in `native/systems/materials/epic/`, each file with the ARCHITECTURE §1a header and Epic's notices, and a row in `docs/SOURCES.md`. `FastMath.ush` and other third-party shader code are never ported (sky DESIGN §13); write our own. Never read UE files from game installs.

No product names in our identifiers: "Substrate" appears only in documentation that describes the source.

**Fidelity.** The shading terms and coverage rules above are ports; the compiler, the surface model, energy handling, fuzz albedo and subsurface wrap are our own and simpler than UE's. Release text must not claim parity.

## 3. The library

### 3.1 Documents

All are registered by the host with a host-chosen 32-bit id (FNV-1a of the asset GUID in Unity). Registering an existing id replaces it. They are assets, so the host registers them again after a hot-swap; they are not in the state blob.

| Document | Holds |
|---|---|
| Layer | One slab: a value per attribute (`AGES_MAT_ATTR_*`), optional texture binding per attribute (texture id, channels, UV set), UV transform, flags (metallic workflow) |
| Blend | A mask: source (constant, texture channel, vertex colour, height, slope), weight, contrast, bias, and which attributes a *blend* operator touches |
| Material | Blend mode (opaque, masked, translucent), flags (two-sided), alpha cutoff, and an ordered list of `{layer or sub-material, blend, operator}`. Entry 0 is the base |

### 3.2 Compile

1. Resolve sub-materials depth-first (limit 4 deep; cycles are `AGES_MAT_ERR_CYCLE`).
2. Apply the instance's layer switches (a disabled entry is dropped).
3. Turn the stack into a postfix program (`ir.hpp`). A blend whose top operand has several closures becomes horizontal. Metallic-workflow values are **not** converted here (textures may supply them); the slab keeps the metallic feature and the shader converts.
4. Fit the budget: while closures exceed `max_closures`, turn the first operator in program order whose top operand has one closure (horizontal, vertical or add) into a blend. A folded horizontal or add becomes a blend of all attributes. A folded vertical becomes a *coat blend* (UE's vertical parameter blending, ported): the base shows through the top slab's transmittance, the top adds its own reflectance, and roughness moves towards the top as the top hides the base. Count folds in `folded_ops`.
5. Assign texture slots by default texture id, in first-use order (limit 16; over it is `AGES_MAT_ERR_TOO_MANY_TEXTURES`).
6. Compute the **topology hash** from structure only: blend mode, flags, per-closure feature bits, which attribute samples which texture slot, the operator list, blend sources and attribute masks. Never from numeric values.
7. Lay out the parameter block: `ages_mat_gpu_header`, then one `ages_mat_gpu_slab` per layer slot, then one `ages_mat_gpu_blend` per blend. All are multiples of `float4`.

### 3.3 Instances

An instance names a material (or another instance's material, by cloning it) and holds overrides: `(entry path, attribute) → float4`, blend overrides, texture overrides (default id → id, so slots do not move) and layer switches. Handles are stable across hot-swap and are the only live state. `take_dirty` returns instances whose block, textures or topology changed since the last call, with flags saying which.

### 3.4 Surface model shared with HLSL

The shader builds a short list of **closures**. Each has a slab, a coverage `weight` (starting at the slab's coverage) and an RGB `throughput`. Each list also tracks its own total coverage `a`, which becomes the opacity of masked and translucent materials.

| Operator (next layer `L`, mask `m`) | Effect on the list |
|---|---|
| blend | move the most recent closure's attributes towards `L` by `wL·m / (wL·m + w·(1−m))`, for the attributes in the blend's mask; weight and `a` lerp by `m` when coverage is in the mask |
| horizontal | lower weights × `(1 − m)`; `L` weights × `m`; `a = lerp(a, aL, m)` |
| vertical | `L` weights × `m`; lower throughputs × `lerp(1, T, w)` for each closure of `L`; `a` = layering coverage of `m·aL` over `a` |
| add | `L` weights × `m`; `a = saturate(a + m·aL)` |

`T` is the transmittance through a slab: `exp(−thickness / (NoV · mfp))` per channel, times `(1 − F)` at the interface. A zero mean free path means opaque. Lighting is `Σ weight · throughput · BSDF(closure, light)`.

### 3.5 HLSL generation

`topology_hlsl` returns text that includes `ages_mat_surface.hlsl` and defines:

```
#define AGES_MAT_CLOSURES n
#define AGES_MAT_TEXTURES k
void AgesMatBuildSurface(AgesMatInputs IN, uint base, out AgesMatSurface S);
```

`base` is the instance's offset into `StructuredBuffer<float4> _AgesMatParams`. Textures are `_AgesMatTex0 … 15`, declared through macros from the host adapter. The generator uses only identifiers from our library, writes no engine names, and formats nothing from user strings.

## 4. The C ABI

`ages_materials.h` is the contract. In brief:

| Call | Thread |
|---|---|
| `layer_set / layer_remove`, `blend_set / blend_remove`, `material_set / material_remove` | MAIN |
| `material_compile` (compiles and caches; returns hash, counts, sizes, notes) | MAIN |
| `instance_create / destroy / reset`, `instance_set_params`, `instance_set_textures`, `instance_set_layer` | MAIN |
| `instance_info`, `instance_write_params`, `instance_textures`, `topology_hlsl`, `stats` | READ |
| `take_dirty` | MAIN |

- Errors: `-100 … -199` for missing asset, cycle, depth, too many textures, too many entries.
- Capabilities: `AGES_CAP_STATE_SAVE`, `AGES_CAP_DETERMINISTIC`.
- State blob (schema 1): chunk `MATI` (instances and overrides, required). Compiled results are rebuilt on demand. After `state_load` every instance is dirty.
- Descriptions and blobs are untrusted: check sizes, counts, indices, ids and NaNs.
- `ages_space` is only used for the slope mask (`space.up`), written into the GPU header.

## 5. Unity binding (`com.twest.ages.materials`)

The full plan. Today the compiler runs from the inspector, the buffer owner is `MaterialsRuntime`, and a shader per topology is kept without a `Material` sub-asset.

- **Assets:** `AgesMaterialLayer`, `AgesMaterialBlend`, `AgesLayeredMaterial`, `AgesMaterialInstanceAsset` ScriptableObjects (Create → AGES → Materials).
- **Compiler (editor):** on save, register documents, compile, and write `Assets/AgesGenerated/Materials/<hash>.shader` (URP template + generated HLSL) and a Unity `Material` sub-asset. Unchanged hash means no rewrite. Player builds therefore need no runtime shader compilation.
- **Runtime:** `AgesMaterialSystem` owns the global parameter `GraphicsBuffer`, drains `take_dirty` once a frame and uploads changed blocks. `AgesMaterialBinder` component creates a runtime instance for a renderer. A runtime layer switch that changes topology needs a shader already generated at edit time; the inspector offers "prewarm variants".
- **URP template passes:** forward-lit (main light, additional lights, shadows, SH ambient, reflection probes, fog), shadow caster, depth, depth-normals, meta. No renderer feature.
- **Editor UX** (`docs/EDITOR-UX.md`: UI Toolkit, AGES stylesheet, `AgesInspector`, undo, no modal boxes):
  - Layered material inspector: reorderable layer stack with operator and blend pickers, closure-budget readout with a warning when operators were folded, preview.
  - Layer and blend inspectors with swatches and live preview.
  - Window → AGES → Materials → **Layer Stack**: stack, per-layer isolate toggle, mask view, topology and shader cost readout, copy generated HLSL.
  - Instance inspector: override checkboxes per parameter, "revert".
  - Samples: car paint (flakes under clear coat), rusted metal (blend), wet stone (vertical water film), velvet (fuzz).

## 6. Dependencies on systems on `main`

`ages_core`, the loader, `ages_host_cli`, `scripts/gen_bindings.py` (its default maps `materials` to `com.twest.ages.materials` / `Ages.Materials`, so no table change), `com.twest.ages`, `com.twest.ages.editor`, URP 17.7. No other system library. `sky` works with these shaders only through URP's ambient probe and reflection cubemap, and its fog composite, with no code dependency (unverified until run).

## 7. Tests and validator

**ctest** (`native/systems/materials/tests/`): document validation and hostile input; sub-material cycles and depth; budget folding at 1/2/4/8; topology hash is unchanged by parameter edits and changed by structure edits; parameter block layout and values; determinism (two compiles, same bytes); state round trip, corrupt-blob fuzz, handle stability; generated HLSL matches golden files.

**CLI:** `native/hosts/cli/scenarios_materials.c`: register a car-paint stack, 1000 instances, edit parameters, hot-swap every N frames, compare blocks with an uninterrupted run.

**Headers:** `native/tests/headers/check_materials_headers.sh` (gcc, clang, MinGW; C11 and C++17).

**Shaders:** compile every golden topology with the pinned DXC through a stub adapter (`scripts/check_materials_shaders.sh`).

**Unity validator** (`Tools/AGES/Materials/Validate`, batch mode, `AGES-PASS`/`AGES-FAIL`): C# struct sizes match `layout_dump`; sample assets compile with no shader errors; a parameter edit changes pixels without rewriting the shader; a furnace test (white environment, white albedo) stays within bounds of 1 for each operator; one closure with default values is close to URP Lit; hot-swap keeps instances.

## 8. Risks

- **Simpler than UE** in energy conservation, rough refraction, sheen and subsurface (§2, "LATER" rows): results will differ from UE.
- **Nothing compiled yet:** expect compile fixes in C++, HLSL and C#.
- **URP forward lighting API** differs across URP versions; keep it behind one adapter file.
- **Shader variants:** each topology is a shader. The validator reports the count.
- **Texture limit:** 16 per material and SM 5.0 sampler limits; share samplers.
- **EULA:** a package containing `EpicDerived` shaders and a library with `epic/` code carries the §1a notices.
