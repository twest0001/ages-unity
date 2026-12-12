# Sky: design (ages_sky)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **sky**. It covers a physically based sky and atmosphere, exponential height fog, froxel volumetric fog, volumetric clouds with cloud shadows and sky AO, and local fog volumes, all in the style of UE 5.9's environment components. The contracts are committed and compile-checked:

| Header | Who | What it is |
|---|---|---|
| `native/systems/sky/include/ages/ages_sky.h` | public ABI (our code, MIT) | Function table, parameter blocks, frame input/output, the per-view **GPU constant blocks** shared byte-for-byte with HLSL, the 48-byte local-fog record |
| `native/systems/sky/epic/internal/ages/epic/ages_sky_epic.h` | internal, derived (EULA only) | C declarations of the ported CPU algorithms (atmosphere setup, view referential, fog constants, froxel grid, cloud shadow matrices, cloud render-target state, fog-volume packing) |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_sky_headers.sh` (gcc, clang, MinGW; C11 and C++17; `-Wall -Wextra -Wpedantic -Wpadded -Werror`; the derived header too) prints `AGES-PASS sky headers`. `scripts/gen_bindings.py` parses `ages_sky.h` into `Packages/com.twest.ages.sky/Runtime/Generated/AgesSky.g.cs` (namespace `Ages.Sky`), and its `layout_dump.c` compiles and runs (checked in a scratch copy with stub package folders).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched file by file into the local UE 5.9.0 source tree (§12).

---

## 0. Decisions at a glance

1. **One small native library, most of the port is HLSL.** In UE nearly all sky work is shaders; the C++ side is parameter setup. So `ages_sky` (system `sky`) is the CPU half: validated parameter blocks, LUT invalidation, light colour through the atmosphere, resource sizes, matrices, temporal indices, fog-volume packing. The shaders are ported into an engine-neutral HLSL library in the Unity package (`Shaders/EpicDerived/`), usable by any engine with an HLSL→SPIR-V/DXIL path.
2. **One constant block per view, defined in C.** `build_frame` fills `ages_sky_gpu_constants` (2624 bytes). Its fields are only `float4`/`uint4`/`float4x4`, so the C layout *is* the HLSL cbuffer layout; `scripts/gen_sky_hlsl.py` emits the HLSL twin from the header. No hand-maintained duplicate. The layout is our own design (field choice and packing are ours), so it can stay in the public MIT header; only the code that fills it is derived.
3. **No threads, no RANGE phases, no ABI addition.** The CPU work is a few microseconds per view (one 15-sample integration per light, a handful of matrices, a sort of ≤ 4096 fog volumes). Everything is MAIN or READ. The `parallel_for` diff the dispatch invited is **not needed** (§6).
4. **Physical units in the API, host units on the GPU.** Planet-scale values are km and 1/km (UE's own sky units); fog is metres and 1/m (UE's per-cm values × 100); light is lux. The library converts with `space.meters_per_unit` when it writes GPU constants. Every axis comes from `ages_space` (§8).
5. **Our own cloud density model.** UE's clouds are driven by a user material graph and its default material is Epic content. AGES ships a fixed, parameterised model (`ages_sky_cloud_model`, our code) with procedurally generated noise volumes, plus a shader hook `AGES_SKY_CLOUD_MODEL` so a project can supply its own function (a Shader Graph custom-function path comes at M3).
6. **Third-party shader code is not ported.** `Random.ush` (licences "None available" in its `.tps`, plus ashima noise), `FastMath.ush` (ShaderFastLibs) and the blue-noise texture are replaced by our own code and a generated texture (§13).
7. **Unity: URP RenderGraph renderer feature** that runs LUTs → sky-view/AP → cloud shadows → volumetric fog → clouds → sky and composite before transparents, drives the main `Light`'s colour, and feeds URP's ambient probe and reflection cubemap (§9).
8. **Hot-swap without a pop.** The state blob holds parameters, quality, per-view temporal counters and the wind offset; GPU histories are engine-owned and survive the swap. After a load the first frame flags LUTs dirty and rebuilds them to identical values (§7).

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Atmosphere: transmittance, multi-scattering, sky-view, AP volume, distant sky light LUTs; sky pass; aerial perspective on opaque; sun disc; main-light colour from transmittance; ambient SH + reflection cubemap; presets; hot-swap |
| M2 | Exponential height fog (2 layers, directional inscattering, cubemap inscattering) and froxel volumetric fog (main light + URP shadow map + sky light; temporal reprojection) |
| M3 | Volumetric clouds: our density model, trace (quarter res) + reconstruction (half res) + compose; cloud shadow maps on surfaces/atmosphere/fog; cloud sky AO; Shader Graph cloud hook |
| M4 | Local fog volumes: splat pass, tiled culling, into volumetric fog; additional (local) lights in volumetric fog |
| M5 | Polish: second atmosphere light (moon), reflection-capture views, quality presets tuned per platform, paste-import of component text |

Out of scope: UE's material graph and material domain for clouds, UE dynamic GI / ray-traced / VSM paths, virtual-shadow-map sampling, light-function atlas, mobile renderer paths, Substrate, debug visualisation shaders that use `ColorMap`/`MiniFont`, path-tracer sky, real-time sky capture's per-face batching (we do a simpler capture, §9), `DistanceFieldAO`, volumetric lightmaps, translucency lighting volume.

Pairs with `ephem` (sun/moon positions, star field): `ephem` will only write `ages_sky_light.direction_to_light` and illuminance.

---

## 2. Port map (UE 5.9 → AGES)

Legend as in the animation design: **PORT** algorithm ported into `epic/` (CPU) or `Shaders/EpicDerived/` (GPU), renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code instead. **ENGINE** Unity binding. **SKIP** not used. Paths relative to `Engine/`.

### 2.1 CPU (`native/systems/sky/epic/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Source/Runtime/Engine/Public/Rendering/SkyAtmosphereCommonData.{h,cpp}` (`FAtmosphereSetup`) | 331 | **PORT** | `InternalInit` (radii, coefficients, ozone tent → two linear layers, multi-scattering clamp), `ComputeViewData` (camera snapped 5 m above ground, sky-view referential, Duff 2017 basis fallback), `GetTransmittanceAtGroundLevel` (15 samples). Z-up literals → `space.up`; cm → host units; the working-colour-space conversion is identity (we are Rec.709 only). LUT version = CRC32 over the LUT inputs, as UE. |
| `Source/Runtime/Engine/Private/Components/SkyAtmosphereComponent.cpp`, `ExponentialHeightFogComponent.cpp`, `VolumetricCloudComponent.cpp`, `LocalFogVolumeComponent.cpp` (+ `Classes/Components/*.h`) | ~2.4k | **ADAPT** | Only defaults, clamps (`ClampMin/Max` metadata) and the scene-proxy field derivations. UObject, editor, serialization, Blueprint setters dropped. Defaults become `default_*` (§4). |
| `Source/Runtime/Renderer/Private/SkyAtmosphereRendering.cpp` | 2460 | **ADAPT** | `SetupSkyAtmosphereInternalCommonParameters` (sample counts, LUT sizes, AP slice depth), `PrepareSunLightProxy` (light transmittance), sun disc luminance; the pass list becomes `passes` bits. RDG, permutations, debug draw → SKIP. |
| `Source/Runtime/Renderer/Private/FogRendering.cpp`, `SceneCore.cpp` (`FExponentialHeightFogSceneInfo`) | 1016 | **PORT** | `InitFogConstants`: collapsed densities `d·2^clamp(-f·(h_obs−h_fog), −125, 126)`, observer clamp, second layer, cutoff/start/end, inscattering cubemap params, directional inscattering. |
| `Source/Runtime/Renderer/Private/VolumetricFog.cpp`, `VolumetricFogShared.h` | 2259 | **ADAPT** | Grid size, grid Z params, Halton jitter (frame & 1023, bases 2/3/5), history-miss supersample offsets, history weight, UV max. Light injection setup is replaced by our directional + sky-light path (M2) and URP light lists (M4). UE dynamic GI/VSM/light-function atlas/DFAO → SKIP. |
| `CalculateGridZParams` (froxel slice distribution) | — | **PORT** | **Not in the files we read** (not in `SceneRendering.{h,cpp}`, `LightGridInjection.cpp`, `VolumetricFog.cpp`). We locate it in the 5.9.0 tree (candidates: `Renderer/Private/LightGridInjection.h`, `VolumetricFog*.h`, `SceneRendering*.cpp`) and ports it. |
| `Source/Runtime/Renderer/Private/VolumetricCloudRendering.cpp` (`InitVolumetricCloudsForViews`, shadow-map setup) | 3254 | **ADAPT** | Layer constants, sample-count clamps, cloud shadow map ortho matrices (anchor under camera, snap length, texel snap, light at 2× extent, horizon sample multiplier), sky AO matrix. `FLookAtMatrix` with Z-up literal → `space.up`, fallback `space.forward`. Reversed-Z D3D ortho → our documented convention (`[−1,1]² × [0,1]`, reversed, §5.4). |
| `Source/Runtime/Renderer/Private/VolumetricRenderTarget.cpp`, `VolumetricRenderTargetViewStateData.h` | 1469 | **PORT** | Per-view ping-pong, `FrameId mod downsample²`, dithering tables, mode/downsample table, history validity, upsampling-mode override. |
| `Source/Runtime/Renderer/Private/LocalFogVolumeRendering.cpp`, `Engine/Private/LocalFogVolumeSceneProxy.cpp` | 1264 | **PORT** | 48-byte instance packing (fp32 position/scale, fp16 inverse-rotation rows, 11-11-10, unorm8), sort key `(127−priority):16 | distance:32 | index:16`, keep the last N per view. Volume local up = `space.up` remapped to UE's local Z. |
| `Source/Runtime/Renderer/Private/Froxel/*` | ~1k | **SKIP** | Sparse froxel grid used by the VSM/one-pass projection path; not needed. |
| `Source/Runtime/Renderer/Private/SkyPassRendering.cpp`, `FogSeparateComposition.cpp`, `VolumetricFogLightFunction.cpp`, `VolumetricFogVoxelization.cpp` | — | **SKIP / ENGINE** | Mesh-pass plumbing; the Unity feature owns pass ordering. Primitive voxelization into froxels (particles) is out of scope. |

### 2.2 GPU (`Packages/com.twest.ages.sky/Shaders/EpicDerived/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Shaders/Private/SkyAtmosphere.usf`, `SkyAtmosphereCommon.ush` | 1953+359 | **PORT** | Transmittance / MS / distant-sky-light / sky-view / AP-volume LUT kernels, ray-marched sky (fallback), sky-from-LUT pixel shader, AP on opaque. VSM and `ShadowProjectionCommon` sampling → our `ages_sky_sample_light_shadow()` hook (URP main-light shadow map in Unity). `MiniFont`/debug → SKIP. |
| `ParticipatingMediaCommon.ush` | 406 | **PORT** | Phase functions, extinction helpers, Hillaire 2020 ms approximations. Uses `FastMath.ush` → our `ages_sky_fastmath.hlsl`. |
| `HeightFogCommon.ush`, `HeightFogPixelShader.usf`, `HeightFogVertexShader.usf` | 651 | **PORT** | Height fog line integral, cubemap and directional inscattering, sky-atmosphere ambient contribution. `.z` height reads → `dot(p, up)` (§8). |
| `FogScreenSpaceScattering.ush` | — | **SKIP** (M5 maybe) | |
| `VolumetricFog.usf` | 1277 | **ADAPT** | Material-setup (height fog + global emissive/albedo), light scattering (directional + sky light SH + local lights M4), final integration. UE dynamic GI / ray tracing / DFAO / light-function atlas / volumetric lightmap / VSM paths removed; shadows via our hook. |
| `LocalFogVolumes/LocalFogVolumeCommon.ush`, `LocalFogVolumeSplat.usf`, `LocalFogVolumeTiledCulling.usf` | 438+153+158 | **PORT** | Analytic sphere + height integral, tiled culling, splat. |
| `VolumetricCloud.usf`, `VolumetricCloudCommon.ush` | 2488+128 | **ADAPT** | Ray march, cloud shadow map trace + filter, sky AO trace, light sampling with atmosphere transmittance, multi-scattering octaves. The `/Engine/Generated/Material.ush` call becomes `AgesSkyCloudSample(...)` (our model). `float3(0,0,−1)` at line 1012 and other axis literals → `up`. |
| `VolumetricCloudMaterialPixelCommon.ush` | — | **ADAPT** | The material output struct only (extinction, albedo, emissive, AO, phase g/g2/blend, ms factors, conservative density) — our model fills it. |
| `VolumetricRenderTarget.usf` | 1457 | **ADAPT** | Reconstruction (checkerboard/bilateral upsample, history reprojection, disocclusion) and compose. Substrate and `SceneTextureParameters` → our bindings. |
| `BlueNoise.ush`, `BlueNoiseCommon.ush` | — | **ADAPT** | The sampling code only; the texture is ours (generated, §13). |
| `Random.ush` | — | **OWN** | Never ported (third-party, licences "None available"). Our `ages_sky_random.hlsl`: PCG hash, interleaved gradient noise. |
| `FastMath.ush` | — | **OWN** | ShaderFastLibs (MIT third-party). We write our own acos/atan/rcp approximations. |
| `MonteCarlo.ush`, `SHCommon.ush` | — | **PORT** (only used functions) | Uniform sphere sampling, SH2/SH3 evaluate, for ambient. |
| `ColorMap.ush`, `MiniFontCommon.ush`, `ShaderPrint.ush` | — | **SKIP** | Debug only. |

### 2.3 Engine side (`Packages/com.twest.ages.sky/`)

Components, renderer feature, ScriptableObjects, editor tools, sample: all **ENGINE**, our code (§9).

---

## 3. Folders

```
native/systems/sky/
  CMakeLists.txt                     A   ages_add_system(sky SOURCES ... TESTS ...)
  include/ages/ages_sky.h            ours (public contract)
  epic/internal/ages/epic/ages_sky_epic.h   ours (derived contract)
  epic/sky_atmosphere.c              A   FAtmosphereSetup, transmittance, view data, LUT sizes
  epic/sky_fog.c                     A   height fog constants, froxel grid, jitter
  epic/sky_clouds.c                  A   cloud constants, shadow/AO matrices, VRT state
  epic/sky_local_fog.c               A   packing, sort key
  epic/sky_defaults.c                A   UE component defaults and clamp ranges (derived, §11)
  src/sky_plugin.c                   A   plugin desc, handles, tables, query
  src/sky_params.c                   A   presets, validation, unit conversion (calls epic/sky_defaults.c)
  src/sky_frame.c                    A   build_frame glue, view state, fog-volume culling and sort
  src/sky_state.c                    A   state blob (SKYP/SKYV/SKYF)
  tests/                             A   ctests (§10)
native/hosts/cli/scenarios_sky.c     A   swaptest + golden constants scenario
native/tests/headers/                ours
scripts/gen_sky_hlsl.py              B   header → HLSL constants
scripts/check_sky_axes.sh            B   shader axis/unit grep gate
scripts/check_sky_shaders.sh         B   DXC compile of every entry point (~/tools/dxc/bin/dxc)
Packages/com.twest.ages.sky/
  Runtime/Generated/AgesSky.g.cs     generated (gen_bindings.py)
  Runtime/                           D   components, renderer feature, quality assets
  Editor/                            D   inspectors, menus, debug window, importer
  ShaderLibrary/Generated/ages_sky_constants.g.hlsl   B (generated, committed)
  ShaderLibrary/                     B   ages_sky_bindings.hlsl, ages_sky_common.hlsl, ages_sky_random.hlsl, ages_sky_fastmath.hlsl (ours)
  Shaders/EpicDerived/Atmosphere/    B   ported atmosphere, height fog, volumetric fog, local fog
  Shaders/EpicDerived/Clouds/        C   ported clouds, reconstruction
  ShaderLibrary/Clouds/              C   ages_sky_cloud_model.hlsl, noise generators (ours)
  Shaders/Unity/                     D   .shader / .compute adapters (ours)
  Samples~/SkySample/                D
  LICENSE-UnrealEngine-EULA.md, NOTICE.md, README.md, package.json   D
```

`EpicDerived/` holds only derived files; our files never sit there (ARCHITECTURE §1a rule 1).

---

## 4. Data model

**Handles** (`AGES_DEFINE_HANDLE`): `ages_sky` (one environment: atmosphere + fog + clouds + lights + fog volumes; usually one per scene), `ages_sky_view` (per camera temporal state), `ages_sky_fog_volume`.

**Parameter blocks** (extensible: `size`, `version` first; copied, validated and clamped on `set_*`; `get_*` returns the clamped copy):

| Block | Size | Mirrors | Units |
|---|---|---|---|
| `ages_sky_quality` | 256 | UE console variables (`r.SkyAtmosphere.*`, `r.VolumetricFog.*`, `r.VolumetricCloud.*`, `r.VolumetricRenderTarget.*`, `r.LocalFogVolume.*`) | km, pixels, counts |
| `ages_sky_atmosphere` | 188 | `USkyAtmosphereComponent` | km, 1/km, rad |
| `ages_sky_height_fog` | 192 | `UExponentialHeightFogComponent` | m, 1/m (base-2 falloff), cd/m² |
| `ages_sky_clouds` (+ `ages_sky_cloud_model` 104) | 204 | `UVolumetricCloudComponent` + our model | km, 1/m, tiles/km, m/s |
| `ages_sky_light` (≤ 2) | 88 | directional light's atmosphere/cloud settings | lux, rad, km |
| `ages_sky_fog_volume_desc` | 104 | `ULocalFogVolumeComponent` | transform in host units, UE's unit-sphere densities |

**Defaults** (`default_*`, also the `DESKTOP` preset) are UE 5.9's, converted: Earth atmosphere (R 6360 km, 60 km, Rayleigh 0.0331/km × (0.175, 0.410, 1), 8 km; Mie 0.003996 / 0.000444 /km, g 0.8, 1.2 km; ozone 0.001881/km × (0.346, 1, 0.045), tent 25 km ± 15); height fog density 0.002/m, falloff 0.02/m (UE 0.02 and 0.2); clouds 5–15 km; sun 10 lux, 0.5357° disc. The directional-light defaults are from memory and We verify them against `Engine/Source/Runtime/Engine/Private/Components/DirectionalLightComponent.cpp`.

**Human-scale fog default (Unity side).** The native default above is UE's (0.002/m), tuned for landscapes seen over kilometres. Because the fog is lit by the atmosphere's ambient colour, that density already lifts shadows and washes colour out of a courtyard 20 to 50 m across. `SkySystem.Defaults(SkyHeightFogSettings)` therefore sets `densityPerM` to `SkyHaze.HumanScaleDensityPerM` (0.0005/m: about 2% fog at 40 m, 40% at 1 km) after reading the native defaults; the native library and its tests are unchanged. Existing components keep their stored values. Typing a UE-style number such as 0.02 into the 1/m field gives ten times too much fog (UE's FogDensity is this value × 10), which is the usual cause of a milky scene. The Height Fog inspector warns when the opacity at 20 to 50 m (half the scene's width) would pass 25% in a scene under 300 m across, and offers **Make crisp**. The presets that want visible haze set their own density from `SkyHaze.LandscapeDensityPerM`.

**Fog unit conversion** (documented in the header): UE stores `FogDensity/1000` per cm, so the per-metre value is UE value × 0.1. Same for `FogHeightFalloff`. UE distances in cm ÷ 100. Local fog volume densities and falloff stay in UE's unit-sphere convention (they are relative to the volume).

**Per-view state** (library-owned): frame counters, previous unjittered matrix (re-based to the new camera in double), previous camera position, previous jitter, VRT state (`ages_sky_epic_vrt_state`), fog history validity and pre-exposure, last LUT version seen, resource sizes last reported.

**Per-sky state**: blocks, lights, LUT version, accumulated cloud wind offset (double, wrapped to the noise period), simulation time, fog-volume pool.

---

## 5. C ABI

Full text in `ages_sky.h`. Table `ages_sky_api` (`size`, `version` = `AGES_SKY_API_MINOR`, 26 functions):

| Group | Functions | Marking |
|---|---|---|
| Defaults | `quality_preset`, `default_atmosphere`, `default_height_fog`, `default_clouds`, `default_light`, `default_fog_volume` | ANY (pure) |
| Sky | `sky_create`, `sky_destroy` / `sky_info` | MAIN / READ |
| Parameters | `set_quality`, `set_atmosphere`, `set_height_fog`, `set_clouds`, `set_lights` / `get_*` | MAIN / READ |
| Fog volumes | `fog_volume_create`, `fog_volume_destroy`, `fog_volumes_update` (batch) | MAIN |
| Views | `view_create`, `view_destroy` | MAIN |
| Frame | `build_frame` | MAIN |
| Queries | `light_transmittance`, `lights_evaluate` | READ |

### 5.1 Frame contract

`build_frame(sky, view, input, out, out_constants, out_fog_volumes)` once per view per rendered frame:
- **Input** (`ages_sky_frame_input`, 160 B): camera position as `double[3]`, forward, the **camera-relative unjittered** world→clip matrix in the host's convention plus `clip_flags` (`DEPTH_ZERO_TO_ONE`, `REVERSED_Z`, `UV_Y_DOWN`, `ORTHOGRAPHIC`), jitter in pixels, near plane, viewport and buffer sizes, frame index, flags (`CAMERA_CUT`, `FOG_SHOW`), delta time, pre-exposure.
- **Output** (`ages_sky_frame_output`, 208 B): `dirty` bits (LUTs, resources, histories, cloud noise, ambient), `passes` bits (which passes to run this frame), every resource size (`ages_sky_resource_sizes`), current reconstruction index, LUT version, and the two evaluated lights.
- **Constants** (`ages_sky_gpu_constants`, 2624 B): view, lights, atmosphere, height fog, volumetric fog, clouds, local fog blocks. Uploaded unchanged as one constant buffer `AgesSkyConstants`.
- **Fog volumes**: up to `min(view capacity, local_fog_tile_max_instance_count)` packed 48-byte records, sorted, written to the host's `ages_view` (zero-copy into a mapped `GraphicsBuffer` in Unity).

Re-basing: all positions in the constants are **camera-relative** (UE's translated world). Large worlds stay precise because the library subtracts in double. Previous-frame matrices are re-based to the current camera.

### 5.2 Validation

Every entry validates handles (generation), `size/version` (older versions accepted: fields beyond the caller's `size` take defaults), finite floats (NaN/Inf → `AGES_ERR_INVALID_ARG`), and clamps ranges as UE's `ClampMin/ClampMax` and cvar clamps do. Bad input never crashes; fuzzed state blobs return `AGES_ERR_CORRUPT_DATA`.

### 5.3 Versioning

`AGES_SKY_API_MAJOR 1`, `MINOR 0`, `STATE_SCHEMA 1`. Constant-block layout is versioned by the API minor: any change to a `ages_sky_gpu_*` struct is an API change and regenerates the HLSL twin; `query("gpu_layout")` returns `sizeof(ages_sky_gpu_constants)` so a host can refuse a mismatched library before uploading.

### 5.4 Cloud shadow map convention

The shadow and sky-AO matrices map camera-relative world positions to an orthographic light clip space of our own: x, y in [−1, 1], z in [0, 1] **reversed** (near = 1), independent of the host's clip flags (the shadow maps are sampled only by our shaders). `shadow_map_light_clip_to_cr` is the exact inverse.

### 5.5 RANGE rules

No RANGE entry points (§6). The ARCHITECTURE rule that RANGE functions take no struct over 8 bytes by value is therefore moot; all structs go by pointer anyway.

---

## 6. Threading

- Libraries own no threads (decided). All per-frame CPU work is MAIN: one `build_frame` per view (~2–10 µs measured target; fog-volume cull/sort dominates at 4096 volumes), parameter sets on change only.
- `light_transmittance` and `lights_evaluate` are READ so gameplay code (e.g. a light-sensor) can call them from worker threads between MAIN calls.
- **No `parallel_for` ABI addition.** I considered one for fog-volume culling and for a CPU reference sky (offline tests), and rejected both: culling 4096 spheres against one frustum is ~20 µs single-threaded, and the CPU reference runs only in tests, where the existing optional host `parallel_for` (offline use) is enough.
- GPU work is recorded by the engine (in Unity, on URP's RenderGraph recording thread, inside the renderer feature, after `build_frame` returned on the main thread).

---

## 7. Hot-swap state

State blob = ARCHITECTURE header + chunks:

| Chunk | Flags | Contents |
|---|---|---|
| `SKYP` | `AGES_CHUNK_REQUIRED` | Per sky: handle id/generation, desc, quality, atmosphere, height fog, clouds (incl. model), lights, LUT version, simulation time, wind offset (double ×3) |
| `SKYV` | required | Per view: handle, desc, frame counters, previous matrix/camera/jitter, VRT state, fog history valid + pre-exposure, last LUT version, last reported sizes |
| `SKYF` | required | Per fog volume: handle, owning sky, desc |

All POD written field by field little-endian (no struct memcpy, so padding never leaks). After `state_load`:
- Handles keep their ids and generations, so the binding's handles stay valid.
- The first `build_frame` per sky sets `DIRTY_TRANSMITTANCE_LUT | DIRTY_MULTI_SCATTERING | DIRTY_DISTANT_SKY_LIGHT` (the new library may compute them differently); same parameters → same LUTs → **no pop**.
- Cloud and fog histories are engine textures and stay valid: `DIRTY_*_HISTORY` is **not** raised by a swap, the VRT ping-pong index continues, so reconstruction does not flicker.
- `DIRTY_RESOURCES` only if a size actually changed (a newer library with different defaults).

`ages_host_cli swaptest sky v1 v1 --frames 2000 --every 50` checks that the scenario's observation hash (constants and outputs of every frame, LUT dirty bits masked) is identical with and without swaps.

---

## 8. Axes and units

UE assumes **Z-up, X-forward, left-handed, centimetres**; the atmosphere shaders use km internally.

**Rules (CPU):**
- Every UE use of `FVector::UpVector`, `(0,0,1)`, `.Z` as height → `space.up`; `FVector::ForwardVector` → `space.forward`. Look-at matrices built from `space.up`/`space.forward` with UE's fallback thresholds.
- Every cm literal and `CM_TO_SKY_UNIT` (1e-5) → host units via `world_to_km = meters_per_unit / 1000`.
- Reading `.x/.y/.z` of a world vector in `epic/` needs `/* AGES-AXIS-OK: <reason> */`.

**Rules (GPU):** the atmosphere math is planet-relative (radius from the planet centre) and works in any axes once positions are camera-relative and the planet centre comes from the constants. The axis-specific places are: height-fog height (`.z` in `HeightFogCommon.ush` 242–295), the sky-view referential (built on the CPU), cloud shadow trace directions (`float3(0,0,−1)` in `VolumetricCloud.usf`), local-fog local Z, cubemap rotation about up. All read `AgesSky.view.up`.

**Gate:** `scripts/check_sky_axes.sh` greps `Shaders/EpicDerived/**` and `native/systems/sky/epic/**` for `.z` used as height, `float3(0, 0, ±1)`, `CM_TO_SKY_UNIT`, `KILOMETER_TO_CENTIMETER`, `100000`, `0.00001`, `UpVector` — each hit needs `AGES-AXIS-OK` on the line. Run by `test_native.sh`.

**Space-invariance ctest**: the same scene (camera, sun, fog volumes) expressed in (a) Z-up LH cm, (b) Y-up LH m (Unity), (c) Y-up RH m (Godot) gives: identical km-space atmosphere constants, identical light transmittance (1e-6), fog constants equal after unit scaling, and cloud shadow matrices that map the same world point to the same light-clip point (1e-4).

**Colour and light units.** Illuminance in lux, luminance in cd/m². In Unity the binding sets the URP main light to `color = light.color × transmittance` and `intensity = illuminance_lux × exposure`, and passes `pre_exposure = exposure` so the shaders' luminance lands in the same range. **Default: UE's own 10-lux sun with exposure 1**, which matches URP's default light intensity, so a new scene looks right without a physical camera. A "physical" preset (sun ~120 000 lux, exposure from EV100 ≈ 15) is offered for projects that use exposure control.

---

## 9. Unity binding (`com.twest.ages.sky`)

Depends on the binding core (`AgesSystem<T>` loader wrapper, handle types, `Validation.cs`, `gen_bindings.py`).

**Components** (all `[ExecuteAlways]`, physical units in the inspector, reset-to-defaults from `default_*`):
- `AgesSkyAtmosphere`: atmosphere block; placement from its transform.
- `AgesHeightFog`: height-fog block incl. volumetric fog; origin from its transform.
- `AgesVolumetricClouds`: clouds block + cloud model; optional custom-model material slot (M3).
- `AgesLocalFogVolume`: one fog volume; gizmo sphere.
- `AgesSkyLight`: on a directional `Light`; index 0/1; direction from the transform; drives the `Light`'s colour/intensity from `lights_evaluate` each frame (optional toggle).
- `AgesSkyEnvironment`: owns the `ages_sky` handle, gathers the components in the scene, pushes changed blocks (dirty tracking via `OnValidate` + transform `hasChanged`), owns per-camera `ages_sky_view`s.

**ScriptableObjects:** `AgesSkyQuality` (the quality block; presets Desktop / Low-end / LUT-only / Cinematic; per-platform override list), `AgesSkyPreset` (atmosphere + fog + clouds bundle: Earth clear, Earth hazy, Mars-like, foggy valley).

**Renderer feature** `AgesSkyRendererFeature` (URP 17 RenderGraph), per camera:
1. Main thread (`RenderPipelineManager.beginCameraRendering`): `build_frame` → constants into a `GraphicsBuffer` (constant), fog volumes into a structured buffer; reallocate on `DIRTY_RESOURCES`.
2. `AfterRenderingShadows` (needs URP's main-light shadow map): transmittance / MS / distant-sky-light LUTs when dirty; sky-view LUT; AP volume; cloud shadow maps + sky AO (M3); volumetric fog (M2; main light + URP shadow map + sky-light SH).
3. `AfterRenderingOpaques`: clouds trace → reconstruct → (history ping-pong owned by the feature, per camera); sky pass where depth is far (replaces the skybox: the feature sets `RenderSettings.skybox` to a no-op material while active); fog/AP/LFV/cloud composite full-screen before transparents.
4. Transparents: an include `AgesSkyFog.hlsl` with `AgesSkyApplyFog(color, positionWS)` for custom/Shader Graph transparents (custom-function node). Unmodified URP transparents get URP's own fog only (risk §14).

**Ambient and reflections** (M1): a sky capture view (`AGES_SKY_VIEW_SKY_CAPTURE`) renders the sky + clouds into a small cubemap when `DIRTY_AMBIENT` (or every N frames while the sun moves); a compute pass projects it to SH2 (L2, 9 coefficients) and `AsyncGPUReadback` writes `RenderSettings.ambientProbe`; our GGX prefilter writes `RenderSettings.customReflectionTexture`. No reflection-probe baking needed.

**Main light:** `AgesSkyLight` sets `Light.color`/`intensity` from `lights_evaluate`; URP shadows untouched. Cloud shadows on surfaces (M3): the feature writes a screen-space cloud-shadow factor and multiplies URP's screen-space main-light shadow texture when it is enabled, else provides `AgesSkyCloudShadow(positionWS)` for custom shaders.

**Editor tools:** inspectors with units and UE-equivalent values in tooltips; menu `Tools/AGES/Sky/Create Default Sky` (sun + atmosphere + fog + feature on the active renderer); debug window (LUT previews, froxel slices, cloud shadow map, timings); fog-volume gizmos; **"Paste component text…"** importer that reads property text copied from another engine's details panel (`Key=Value` lines) and maps known keys with unit conversion (named without trademarks).

**Hot-swap in Unity:** handled by the binding core; on reload the feature keeps its RTHandles, re-uploads constants, rebuilds LUTs.

**Unity test sample** `Samples~/SkySample`: a 50 km ground plane, boxes at 0.1, 1, 10, 50 km, a time-of-day slider (sun elevation −10°…90°), fog volume, cloud preset switcher. Batch validators (`AgesSkyValidators`, log `AGES-PASS`/`AGES-FAIL`):
- `TransmittanceLutMatchesCpu`: read back the transmittance LUT at 16 points vs a converged integration done in the validator; We measure the error and sets the tolerance.
- `HotSwapNoPop`: render frame, reload library, render again; max pixel delta < 1/255 (clouds off; with clouds < 2/255).
- `UnitsInvariance`: the same scene at 1 unit = 1 m and 1 unit = 1 cm (scaled transforms) renders within 1/255.
- `HeaderBindingSizes`: generated C# sizes equal `layout_dump` sizes.

---

## 10. Tests

Native ctests:
- `transmittance_reference`: `light_transmittance` vs a double-precision version of the same 15-point quadrature (≤ 0.5% rel); the difference from a 4096-sample integral is printed, not bounded.
- `space_invariance` (§8).
- `lut_version`: changes only on LUT inputs (radii, coefficients, densities, MS factor); not on luminance factors, fog, clouds, lights.
- `referential`: orthonormal, including forward ≈ ±up.
- `fog_constants`: collapsed densities vs UE formula at the clamp edges (±125/126 exponents), observer clamp, second layer.
- `grid_z`: slices monotonic, slice(near) = 0, slice(far) = Z.
- `vrt_dither`: offsets cycle through UE's 2×2 and 4×4 tables in order; mode table.
- `fog_volume_pack`: bit-exact vs vectors computed by hand from UE's packing formulas; sort order with priorities; cap at N.
- `state_roundtrip`: save → load → save is byte-identical; constants identical.
- `fuzz_state`: 10k mutated blobs never crash.
- `validation`: NaN/Inf/bad handles/old sizes.
- `cli`: `ages_host_cli swaptest sky v1 v1 --frames 2000 --every 50` and `ages_host_cli run sky --frames 600` (scenario `scenarios_sky.c`: a day cycle with fog volumes, camera flight and a camera cut; prints the observation hash, golden value kept in the scenario).

Shader checks: compile every kernel with the pinned DXC (v1.9.2609, outside the repo; SM 6.0, DXIL and `-spirv`) through `scripts/check_sky_shaders.sh`, then Unity batch-mode compile as the final gate; `check_sky_axes.sh`; `gen_sky_hlsl.py --check` (generated twin up to date).

---

## 11. Licence and names

- Derived code: `native/systems/sky/epic/**` and `Packages/com.twest.ages.sky/Shaders/EpicDerived/**` only; each file starts with the AGES derived-file header, then Epic's two notice lines verbatim (`Copyright Epic Games…` and `Use of this file is governed by the Unreal Engine End User License Agreement…`). Never MIT.
- Component defaults and clamp ranges copied from UE headers count as derived: they live in `epic/sky_defaults.c`, and `src/` calls them.
- The package contains EULA-only shaders and loads an EULA-only binary, so it ships `LICENSE-UnrealEngine-EULA.md`, the fork notice in `package.json`/README, and publishes the C# binding source free (ARCHITECTURE §1a rules 3, 5, 6).
- Names: `AgesSky*`, `Ages.Sky`, `ages_sky_*`. No "Unreal", "Exponential Height Fog" as a product name is fine as a description but class names are `AgesHeightFog`. UE-style wording only in docs ("UE-style sky atmosphere").
- Off-limits code (SCOPE-ALL): none of it is in this system's path (no FXAA, motion blur, GPU skin cache, SpeedTree, audio codecs).

## 12. Sources

All from UE 5.9.0 (tag `5.9.0-release`, commit `3eff677…`), under `Engine/`:
- `Source/Runtime/Renderer/Private/`: `SkyAtmosphereRendering.{cpp,h}`, `SkyPassRendering.{cpp,h}`, `FogRendering.{cpp,h}`, `FogSeparateComposition.{cpp,h}`, `LocalFogVolumeRendering.{cpp,h}`, `VolumetricCloudRendering.{cpp,h}`, `VolumetricFog.{cpp,h}`, `VolumetricFogShared.h`, `VolumetricFogLightFunction.cpp`, `VolumetricFogVoxelization.cpp`, `VolumetricRenderTarget.{cpp,h}`, `VolumetricRenderTargetViewStateData.h`, `SceneCore.{cpp,h}`, `SceneRendering.{cpp,h}`, `LightGridInjection.cpp`, `LightGrid.h`, `Froxel/*`.
- `Shaders/Private/`: `SkyAtmosphere.usf`, `SkyAtmosphereCommon.ush`, `SkyLighting*Shared.ush`, `HeightFog*.u*`, `FogScreenSpaceScattering.ush`, `FogSeparateComposition.{usf,ush}`, `MobileFog.usf`, `ParticipatingMediaCommon.ush`, `VolumetricCloud.usf`, `VolumetricCloudCommon.ush`, `VolumetricCloudMaterialPixelCommon.ush`, `VolumetricFog.usf`, `VolumetricFogLightFunction.usf`, `VolumetricFogVoxelization.usf`, `VolumetricRenderTarget.usf`, `LocalFogVolumes/*`, `Froxel/*`, `BlueNoise*.ush`, `MonteCarlo.ush`, `SHCommon.ush`, `Random.ush` + `Random1-4.tps`, `FastMath.ush` + `FastMathThirdParty.tps`. `Shaders/Shared/EnvironmentComponentsFlags.h`.
- `Source/Runtime/Engine/`: `Classes/Components/{SkyAtmosphere,ExponentialHeightFog,VolumetricCloud,LocalFogVolume}Component.h`, `Private/Components/` same `.cpp`, `Public/Rendering/{ExponentialHeightFogData.h,SkyAtmosphereCommonData.h,SkyAtmosphereCommonData.cpp}`, `Private/{LocalFogVolumeSceneProxy.cpp,VolumetricCloudProxy.cpp}`.
- Not yet read (tracks fetch): `DirectionalLightComponent.cpp` (light defaults), the file defining `CalculateGridZParams`, `Common.ush` pieces the shaders call (We fetch and ports only used functions), `ReflectionEnvironmentShared.ush`, `VolumeLightingCommon*.ush`, `LightGridCommon.ush` (M4).

Papers (techniques, no code taken): Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique" (EGSR 2020); Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite" (SIGGRAPH 2016 course); Bruneton & Neyret 2008 (transmittance parameterisation; his BSD code not used); Wronski 2014 (froxel fog); Schneider 2015/2017 (cloud density models — inspiration for our own model); Duff et al. 2017 (orthonormal basis).

## 13. Third-party

| Item | Where in UE | Licence | Decision |
|---|---|---|---|
| `Random.ush` noise (fast Perlin, TEA, Perlin) | `Shaders/Private/Random.ush` | `.tps`: "None available" | **Never ported**; own PCG/IGN hash, own Perlin-Worley generator |
| ashima webgl-noise | in `Random.ush` | MIT | Not used |
| ShaderFastLibs | `FastMath.ush` | MIT (Drobot) | Not used; own approximations |
| Blue-noise texture | Engine content | Epic content | Own: void-and-cluster 128² generator (C# editor tool), committed PNG |
| Default cloud material + volume textures | Engine content | Epic content | Own model and generated noise volumes |
| ColorMap tables | `ColorMap.ush` | `.tps` | Debug only; not ported |

No MPL-2.0 (Eigen/fTetWild) in this system. No GPL/LGPL.

## 14. Risks and open decisions

1. **Exposure default** — decided: UE's 10-lux sun and exposure 1 by default; physical sun (~120 000 lux) only as a preset.
2. **Shader compile checks** — decided: a pinned DXC v1.9.2609 (outside the repo, dev tool only, never shipped; it runs on the host and inside `ages-build`). B and C compile with it; Unity batch compile stays the final gate.
3. **`CalculateGridZParams`** location unknown; We find it. Low risk (formula is small and well known; the port must match 5.9 exactly).
4. **Transparent objects**: URP's built-in transparents won't get AP/volumetric fog without our include. Mitigation: include + Shader Graph node; optional "patch URP fog keyword" later.
5. **Volumetric fog light data in URP**: main light shadows come from URP's main-light shadow map (cascades). Local lights: the Unity package passes its own list of URP's visible point and spot lights (up to 16, unshadowed) to the clouds (`SkyLocalLights.cs`, keyword `AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS`); volumetric fog does not use it yet.
10. **Cloud temporal accumulation** (decided): UE 5.9's reconstruction keeps each traced sample unchanged until the pixel is traced again and relies on TSR/TAA after composition to average the ray-march jitter. Unity cameras often run without TAA (render requests, scene view, captures), where that shows as speckle. The reconstruction therefore blends each fresh sample into the reprojected history (weight 0.2), the history clamped to the traced 3×3 neighbourhood; `AGES_SKY_CLOUD_TEMPORAL_ACCUMULATION 0` restores UE's behaviour. The noise index passed to the shader is the whole 64-step index (UE passes it modulo the dither pattern), so a pixel's step offset differs on every visit and the history averages the noise out. The Scene view and the edit-mode Game view repaint only on demand, so `AgesSkyEnvironment.CloudsConverging` stays true until a still camera has rendered 48 frames and the editor repaints the views meanwhile (`SkyCloudConvergence`). The 64-step index applies only where the history accumulates (modes 0 and 2); modes 1 and 3 keep UE's index modulo the pattern, because a new offset every frame sparkles with no history to average it. Both reconstructed and unreconstructed images go through an AGES edge-preserving 3x3 filter (one pass over a tile held in group memory, 3x3 up to strength 0.5 and 5x5 without the far corners above it, weights from cloud and scene distance, transmittance and brightness; the secondary image is not filtered) before they are composed; the history stays unfiltered. Volumetric Clouds has a Cloud quality dropdown (Low, Medium, High, Cinematic; High equals the UE 5.9 defaults of `r.VolumetricRenderTarget.*` and `r.VolumetricCloud.*`, which the Desktop preset already matches).
6. **Cloud cost on low-end**: default RT mode 0 is quarter-res trace; Low-end preset uses fewer samples and no sky AO.
7. **Ambient capture cost**: a 6-face capture with clouds every time the sun moves; mitigated by small cubemaps (64²) and time-slicing faces.
8. **Hot-swap of GPU layout**: a new library with a different constant layout must be refused or the feature must rebuild shaders; `query("gpu_layout")` + versioned HLSL twin cover it.
9. **Paste importer naming** — decided: "Paste component text…" is approved.
