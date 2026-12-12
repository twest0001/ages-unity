# Many lights: design (ages_manylight)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **manylight**. Hundreds to thousands of shadowed point, spot and rect lights at a near-constant cost per pixel: each pixel draws a few light samples by importance, traces one visibility ray per sample, shades what it can see, and a denoiser removes the noise. The method is stochastic direct lighting as UE 5.9 implements it.

| Contract | Who | What |
|---|---|---|
| `native/systems/manylight/include/ages/ages_manylight.h` | public ABI (our code, MIT) | function table, quality and light descriptors, frame input and output, GPU light record, GPU constant block, froxel cell layout |
| `native/systems/manylight/epic/internal/ages/epic/ages_manylight_epic.h` | internal, derived (EULA only) | C declarations of the ported CPU rules (defaults and clamps, buffer sizing, frame index, light power ratio) |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (§11).

---

## 0. Decisions at a glance

1. **The native library is the CPU half.** `ages_manylight` (system `manylight`) owns the light set, packs the per-view GPU light records, keeps the previous-frame light mapping that history guiding needs, sizes the buffers and fills one constant block. It owns no GPU resource.
2. **The GPU half is ported HLSL** in the Unity package (`Shaders/EpicDerived/`), engine-neutral, with explicit bindings.
3. **Per-cell light lists are built on the GPU** by our own compute pass (the source builds its light grid in `LightGridInjection.cpp`, inside its forward renderer; URP's Forward+ structures are internal to URP). Layout in §5. A CPU culler was considered and dropped  to keep the first port small.
4. **Visibility is a pluggable trace.** v1 has two backends: a screen-space depth march (always) and inline hardware ray queries (where `SystemInfo.supportsInlineRayTracing`). Without hardware rays, off-screen occluders do not shadow. A distance-field backend can be added when row 22 (`sdf`) exists; the scope row names it as one of the two dependencies.
5. **Material evaluation is a hook.** `AgesManyLightSurface` and `AgesManyLightEvaluate()` are ours; the Unity adapter fills the surface from URP's GBuffer. The source engine's BRDF, material and area-light files are not ported.
6. **Deferred renderers only in v1.** The Unity feature needs URP **Deferred** or **Deferred+** (GBuffer) and motion vectors. Forward paths are out of scope.
7. **Lights are our own components** (`AgesManyLightSource`), not Unity `Light`s, so URP never lights the same source twice. An editor command converts Unity lights.
8. **Own noise.** The source engine's blue-noise textures and `Random.ush` are not used. M1 uses a hash sequence; M2 adds a generated blue-noise texture.
9. **Hot-swap without losing guiding.** Lights, quality and the per-view previous-frame light table are in the state blob. GPU histories are engine-owned and survive the swap.

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Native light set, packing, state; per-cell light lists; point and spot lights; sample generation; screen traces; shading into diffuse and specular; temporal and spatial denoise; composite; hot-swap |
| M2 | Inline hardware ray traces; history guiding (visible and hidden light hashes, light power ratio); soft shadows from source radius; half-resolution and checkerboard; blue noise |
| M3 | Rect and capsule lights; light profiles and cookies; directional lights as stochastic samples (optional, off by default); lighting layers |
| M4 | Volumetric fog injection (feeds `ages_sky`'s froxel fog through a documented texture) |

Out of scope, and why:

| Left out | Why |
|---|---|
| Virtual-shadow-map traces and page marking | tied to that engine's shadow maps; `com.twest.ages.shadows` has no light-sample API (possible later backend) |
| Hair strands, front-layer translucency, translucency lighting volume | depend on renderer subsystems we do not have |
| Layered-material shading paths, tile types for them | no counterpart in URP's GBuffer |
| Surface-cache / dynamic GI ray hits, far-field traces, ray-generation shader paths | row 29 (`gi`) is separate; URP has no ray-tracing pipeline, so inline queries only |
| Wave intrinsics and per-wave scalarisation | an optimisation; SM 5.0 baseline first |
| Light complexity view, debug print shaders | replaced by our debugger window |
| Reference (multi-pass) mode | tests use our own brute-force reference (§9) |

## 2. Port map (UE 5.9 → AGES)

**PORT** algorithm ported, renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code. **SKIP** not used. Paths relative to `Engine/`.

### 2.1 CPU (`native/systems/manylight/epic/`)

Source folder `Source/Runtime/Renderer/Private/<many-lights>/`.

| UE 5.9 file | Lines | Decision | Notes |
|---|---|---|---|
| `ML.cpp` | 2649 | **ADAPT** | only: downsample factor (modes 0/1/2), samples-per-pixel 2D layout (1→1×1, 2→2×1, 4→2×2), buffer and tile-hash sizes, state frame index, history validity, defaults and clamps of the console variables |
| `MLSampling.cpp` | 559 | **ADAPT** | sampling variable defaults (directional sample fraction and clamp, hidden-light weights, merge rays) |
| `MLResolve.cpp` | 1256 | **ADAPT** | shading-weight limits, history-guide filter, shading confidence |
| `MLDenoising.cpp` | 778 | **ADAPT** | temporal and spatial filter defaults |
| `MLRayTracing.cpp` | 2051 | **ADAPT** | screen-trace defaults (iterations 50, distance 100, depth thickness 0.005 / 0.01, normal bias 0.05); distances are centimetres in the source and metres in our block |
| `MLLightPowerDelta.cpp` + `Shaders/Private/<many-lights>/MLLightPowerDelta.usf` | 164+63 | **PORT** (to CPU) | ratio = previous power / max(power, 0.01), pre-exposure corrected. A few thousand lights is trivial on the CPU, so no GPU pass |
| `MLViewState.h`, `MLInternal.h`, `ML.h` | 858 | read only | state and parameter inventory |
| `MLVisualize*.cpp`, `MLViewFamilyConfig.cpp` | 1616 | **SKIP** | |
| `LightGridInjection.cpp`, `LightGrid.h` | – | **OWN** | our cell-list compute pass (track B2) |

`Source/Runtime/Renderer/Private/StochasticLighting/` (tile classification shared with GI) is read only; our classification is in the HLSL.

### 2.2 GPU (`Packages/com.twest.ages.manylight/Shaders/EpicDerived/`)

Source folder `Shaders/Private/<many-lights>/`. Our file names do not repeat the source's.

| UE 5.9 file | Lines | Decision | Our file | Notes |
|---|---|---|---|---|
| `MLSampling.usf`, `.ush`, `MLSamplingDefinitionsCommon.ush` | 638+142+17 | **PORT** | `Sampling/AgesMLSampleLights.hlsl`, `AgesMLLightSampler.hlsl` | stratified weighted reservoirs over the cell's lights; one random number per reservoir, rescaled after each decision |
| `MLLightTargetPDF.ush` | 60 | **ADAPT** | in `Sampling/AgesMLSampleLights.hlsl` | weight = log2(1 + masked unshadowed luminance × pre-exposure); evaluation through our hook |
| `ML.ush` | 457 | **ADAPT** | `Sampling/AgesMLSampleCommon.hlsl` | tile and sample packing (15-bit light index) |
| `ML.usf`, `MLTileClassification.ush` | 350+21 | **ADAPT** | `Classify/Classification.hlsl` | tiles: empty, lit, rect |
| `MLRayTracing.usf`, `.ush` | 464+65 | **ADAPT** | `Trace/ScreenTrace.hlsl`, `TraceCommon.hlsl` | trace compaction and screen march; `ScreenSpaceShadowRayCast.ush` pieces only as used |
| `Shaders/Private/RayTracing/RayTracingLightSampling.ush`, `RayTracingSphereLight.ush`, `RayTracingRectLight.ush`, `RayTracingCapsuleLight.ush`, `CapsuleLightSampling.ush`, `RectLight.ush` (ray sampling parts) | | **ADAPT** | `Sampling/AgesMLLightRay.hlsl` | shadow ray toward a sphere, rect or capsule by the solid angle it covers |
| `MLHardwareRayTracing.usf` | 383 | **ADAPT** | `Trace/RayQueryTrace.hlsl` | inline path only |
| `MLVisibleLightHash.usf`, `MLFilterVisibleLightHash.usf`, `MLVisibility.ush` | 242+166+71 | **PORT** | `Sampling/AgesMLLightHash.hlsl`, `AgesMLLightHistory.hlsl` | 8×8 tile Bloom bits: 4 words visible, 2 words hidden, then OR with the four neighbours |
| `MLShading.usf`, `.ush` | 624+204 | **ADAPT** | `Sampling/AgesMLResolve.hlsl` | merged samples, weight limits, confidence |
| `MLDenoiser.ush`, `MLDenoiserTemporal.usf`, `MLDenoiserSpatial.usf` | 26+629+595 | **PORT** | `Denoise/DenoiseTemporal.hlsl`, `DenoiseSpatial.hlsl`, `DenoiseCommon.hlsl` | separate diffuse and specular, moments, neighbourhood clamp, variance-guided spatial filter |
| `MLMaterial.ush` | 489 | **OWN** | `ShaderLibrary/ages_manylight_surface.hlsl` | surface struct and BRDF hook |
| `MLVolume*`, `*Translucency*`, `MLVSM*`, `MLLightComplexity.usf`, `MLVisualize*`, `MLDebug.usf` | ~3.6k | **SKIP** (volume: M4) | | |
| `Shaders/Private/StochasticLighting/StochasticLightingUpsample.ush` | 124 | **ADAPT** | in `Sampling/AgesMLResolve.hlsl` | upsample of downsampled samples |
| `BlueNoise.ush`, `Random.ush`, `FastMath.ush` | – | **OWN** | `ShaderLibrary/ages_manylight_random.hlsl` | never ported |
| `Hash.ush` | – | **OWN** | same | xxHash32 of one word, written from the public xxHash specification |

**Provenance note.** Every file came from the same pinned commit, through GitHub's REST and GraphQL APIs.

## 3. Folders

```
native/systems/manylight/
  CMakeLists.txt                                  A
  include/ages/ages_manylight.h                   ours
  epic/internal/ages/epic/ages_manylight_epic.h   ours
  epic/ml_defaults.c  ml_setup.c                  A (derived)
  src/ml_plugin.cpp  ml_objects.cpp  ml_frame.cpp  ml_state.cpp   A
  tests/                                          A
native/hosts/cli/scenarios_manylight.c            C
native/tests/headers/{manylight_headers_check.c,check_manylight_headers.sh}   C
scripts/gen_manylight_hlsl.py  check_manylight_shaders.sh                     C
Packages/com.twest.ages.manylight/
  Runtime/Generated/                              C (gen_bindings.py output)
  Runtime/  Editor/  Shaders/Unity/  Samples~/  Tests/                         D
  ShaderLibrary/                                  B1 (ours, MIT)
  ShaderLibrary/Generated/                        C
  Shaders/EpicDerived/Sampling/                   B1 sampler, target weight, light hash, resolve
  Shaders/EpicDerived/<other>/                    B2 classify, cell lists, traces, denoise
```

## 4. Data model

- **Handles:** `ages_manylight_scene` (a light set), `ages_manylight_view` (one camera's temporal state), `ages_manylight_light`.
- **Light** (`ages_manylight_light_desc`): point, spot, rect or directional; position, range, colour, luminous intensity (cd; lux for directional), direction and tangent, cone angles, source radius and length, rect size, diffuse/specular/volumetric scales, layer mask, shadow flag. Distances in host units.
- **Quality** (`ages_manylight_quality`): downsample mode, samples per pixel, feature flags, weight floor and limits, guiding weights, denoiser and trace settings, froxel grid. `quality_preset(DEFAULT)` is the source engine's defaults; LOW and HIGH are ours.
- **Per view:** state frame index, previous camera and matrix, previous *light handle → frame index* table and light power, history validity, last reported sizes.
- **Limits:** 4 scenes, 16 views per scene, 65 536 lights per scene, **32 767 lights per view** (a sample stores a 15-bit index), up to 256 lights per cell.

## 5. C ABI

`ages_manylight_api`, API 1.0, state schema 1. Full text in the header.

| Group | Functions | Marking |
|---|---|---|
| Defaults | `quality_preset`, `default_light` | ANY |
| Scene | `scene_create`, `scene_destroy`, `set_quality` / `get_quality`, `scene_info` | MAIN / READ |
| Lights | `light_create`, `light_destroy`, `lights_update` (batch) | MAIN |
| Views | `view_create`, `view_destroy` | MAIN |
| Frame | `build_frame` | MAIN |

**Frame pattern.** Per camera: `build_frame` (MAIN: frustum-cull lights, assign frame indices, write light records, previous-index and power-ratio arrays, fill constants) → upload → GPU passes.

**Cell lists** (`_AgesMLCells`, `StructuredBuffer<uint>`, built by the GPU). Stride = 1 + `max_lights_per_cell` words; word 0 = count; then indices into `_AgesMLLights`. Cell = `(z·gridY + y)·gridX + x`, with `x, y` = pixel / `grid_pixel_size` and `z = clamp(floor(log2(viewDepth)·zScale + zBias), 0, gridZ−1)`. `gridZ` = 1 gives plain screen tiles. The pass keeps the first `max_lights_per_cell` lights in index order and counts what it drops.

**Previous-frame mapping.** `out_prev_index[i]` = the index light `i` had in the previous frame of this view, or `0xFFFFFFFF`. The shaders look history hashes up with it, so lights may be added, removed or reordered freely.

**Validation.** Every entry checks handles, `size`/`version`, finite floats; ranges are clamped. Bad input never crashes. State blobs are fuzzed.

## 6. Threading and hot-swap

No library threads and no RANGE entry points in v1: packing 10k lights is well under a millisecond (to be measured). `AGES_CAP_STATE_SAVE`.

State chunks (all required): `MLSC` scenes and quality; `MLLT` lights with handle ids; `MLVW` views: counters, previous camera and matrix, previous light table (handle and power, in record order). Written field by field. GPU data is not saved: the next `build_frame` rebuilds it. A swap must not raise the history-reset bit.

## 7. GPU frame (B1 and B2 kernels, D passes)

Kernels 2, 5 and 6 are B1; the others B2. D owns the whole renderer feature and its pass scheduling. Resource names are the contract. `S` = sample resolution = downsampled size × samples-per-pixel layout.

| # | Kernel | Reads | Writes |
|---|---|---|---|
| 0 | `BuildCells` (B2) | `_AgesMLLights`, depth bounds | `_AgesMLCells` |
| 1 | `ClassifyTiles` | depth, GBuffer | `_AgesMLTileList`, `_AgesMLTileArgs` |
| 2 | `SampleLights` | surface, `_AgesMLLights`, `_AgesMLCells`, `_AgesMLPrevIndex`, `_AgesMLPowerRatio`, `_AgesMLVisibleHashPrev`, `_AgesMLHiddenHashPrev`, motion vectors, depth history | `_AgesMLSamples` (R32_UInt, S), `_AgesMLSampleRays` (R32_UInt, S) |
| 3 | `CompactTraces` | samples | `_AgesMLTraceList`, `_AgesMLTraceArgs` |
| 4 | `TraceScreen`, then `TraceRayQuery` | trace list, depth, normals, (RTAS) | visibility bit in `_AgesMLSamples` |
| 5 | `Resolve` | samples, surface, lights | `_AgesMLDiffuse`, `_AgesMLSpecular` (R11G11B10), `_AgesMLConfidence` (R8) |
| 6 | `UpdateLightHash`, `FilterLightHash` | samples | `_AgesMLVisibleHash`, `_AgesMLHiddenHash` |
| 7 | `DenoiseTemporal` | 5 + histories | `_AgesMLDiffuseHistory`, `_AgesMLSpecularHistory`, `_AgesMLMoments` (RGBA16F), `_AgesMLFrameCount` (R8) |
| 8 | `DenoiseSpatial` | 7, depth, normals | filtered diffuse and specular |
| 9 | `Composite` (ours, D) | 8, GBuffer albedo | adds to camera colour before transparents |

Constants: one cbuffer `AgesManyLightConstants` = `ages_manylight_gpu_constants`, HLSL twin `ShaderLibrary/ages_manylight_constants.hlsl` (hand-written). The block holds only `float4`, `uint4` and `float4x4`, so C and HLSL layouts are identical. All positions are camera-relative.

## 8. Unity binding (`com.twest.ages.manylight`)

Depends on `com.twest.ages`, `com.twest.ages.editor`, URP 17.7, Burst, Collections, Mathematics. Follows `docs/EDITOR-UX.md`.

**Runtime**
- `AgesManyLightSource` (`Component/AGES/Many Lights/Light Source`): one light.
- `AgesManyLightQuality`: the serialised quality block on the renderer feature.
- `AgesManyLightRendererFeature` (RenderGraph): per camera, a frame from `IAgesManyLightFrameSource`, the passes of §7, per-camera histories; owns the ray-tracing acceleration structure when rays are on.
- `AgesManyLightNativeSource`: the frame source backed by this library (`AGES_MANYLIGHT_NATIVE`, once bindings are generated). `AgesManyLightManagedSource` stands in until then.

**Editor**
- `AgesInspector`s with units and issue lists with fix buttons: renderer is not Deferred; feature missing on the active renderer; motion vectors off; hardware rays asked for but unsupported; cell overflow seen last frame.
- `Window/AGES/Many Lights/Debugger` (`AgesWindow`): light counts (scene, in view), per-cell maximum and dropped (read back), buffer sizes, pass timings, hot-swap status chip; views: cell-count heat map, samples per pixel, shading confidence, accumulated frames.
- Scene overlay for the heat map; `GameObject/AGES/Many Lights/{World, Point Light, Spot Light, Rect Light}`; `Tools/AGES/Many Lights/{Set Up Scene, Convert Unity Lights}` (undoable, no dialogs).
- Component icons.

**Sample** `Samples~/ManyLightSample`: a hall with 1 000 moving point and spot lights and occluders.

## 9. Tests and validator

Native ctests (`ages_manylight_*`):

| Test | Checks |
|---|---|
| `defaults` | presets equal the ported defaults; clamps; block versions |
| `objects` | stale and foreign handles, batch update with a stale id, limits, invalid lights and frame inputs |
| `frame_pack` | frustum culling, record contents, camera-relative positions in double, capacity, buffer sizes and depth slices |
| `prev_index` | mapping across destroy and create, camera cut, power ratio and pre-exposure |
| `space_invariance` | Y-up metres, Z-up centimetres and right-handed hosts give the same records |
| `state_roundtrip` | a reloaded library continues identically; mutated blobs are rejected or loaded safely |
| `cli` | `ages_host_cli swaptest manylight v1 v1 --frames 2000 --every 50` keeps the observation hash |

Shader checks: every kernel with the pinned DXC; HLSL twin up to date.

Unity validators (`AgesManyLightValidators`, `AGES-PASS`/`AGES-FAIL`):
- `HeaderBindingSizes`.
- `StochasticMatchesBruteForce`: a still scene with 64 unshadowed lights; mean of 256 frames without denoiser vs a brute-force shader loop over all lights; relative mean error under a tolerance D measures and records.
- `OccluderShadows`: a wall between light and floor darkens the floor with each trace backend.
- `DenoiserConverges`: frame-to-frame variance falls over 32 frames.
- `HotSwapNoPop`: image before and after a reload, same frame index, differs by less than 1/255.

## 10. Licence, names, patents

- Derived code only in `native/systems/manylight/epic/` and `Packages/com.twest.ages.manylight/Shaders/EpicDerived/`, each file with the AGES derived header and Epic's two notice lines (ARCHITECTURE §1a). The package ships the EULA, the fork notice and the free C# binding source.
- Our names: `ages_manylight_*`, `AgesManyLight*`, `Ages.ManyLight`. No Unreal product names in our files, symbols or docs, except where a source path is cited.
- Third-party: no `.tps` file under the two ported folders. The scope row mentions Halton samplers (MIT); the files read here use blue noise and engine random sequences, which we replace, so nothing third-party is carried. the port re-checks every file it includes.
- **Patents (owner decision, SCOPE-ALL §7.3):** stochastic many-light sampling is on the freedom-to-operate list. The EULA gives no express patent licence. This should be cleared before distribution.

## 11. Sources

Under `Engine/`: `Source/Runtime/Renderer/Private/<many-lights>/` (13 files), `Shaders/Private/<many-lights>/` (32 files), `Shaders/Private/StochasticLighting/` (5), `Source/Runtime/Renderer/Private/StochasticLighting/` (5), `Shaders/Shared/MLDefinitions.h`, `Source/Runtime/Renderer/Private/LightGridInjection.cpp` (read for two variables). The whole source tree became local late in the first pass; rows above were written from the files named here.

Papers (techniques, no code taken): Bitterli et al. 2020 (spatiotemporal reservoir resampling); Talbot et al. 2005 (resampled importance sampling); Schied et al. 2017 (variance-guided filtering).

## 12. Risks

1. **Noise without upscaler.** The source engine relies on its temporal upscaler after the denoiser. URP projects without TAA or STP will see more noise; D measures with both.
2. **Screen traces alone leak light** from off-screen occluders. Hardware rays are the real answer; say so in the manual.
3. **Inline ray queries in Unity** on Linux/Vulkan are not verified here. D checks `SystemInfo.supportsInlineRayTracing` on the dev machine first.
4. **GPU cost is unmeasured.** No performance claim until D measures.
5. **Meshes drawn procedurally** (virtual geometry) are not in the acceleration structure; they occlude only through screen traces.
