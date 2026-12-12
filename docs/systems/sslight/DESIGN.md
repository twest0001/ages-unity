# Screen-space lighting: design (ages_sslight)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), Port of **sslight**. Four effects that read the depth buffer, in the style of UE 5.9: ground-truth ambient occlusion (GTAO), screen-space reflections (SSR), screen-space shadows (contact shadows) and screen-space subsurface scattering (SSS). Unity URP is the first binding.

| Header | What it is |
|---|---|
| `native/systems/sslight/include/ages/ages_sslight.h` | Public ABI (our code, MIT): function table, settings, frame input and output, the GPU constant block shared byte for byte with HLSL |
| `native/systems/sslight/epic/internal/ages/epic/ages_sslight_epic.h` | Internal, derived (EULA only): C declarations of the ported CPU algorithms |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched file by file into the local UE 5.9.0 source tree (§11).

## 0. Decisions

1. **One small native library; most of the port is HLSL.** `ages_sslight` (system `sslight`) is the CPU half: validated settings, per-view temporal state, jitter and rotation tables, resource sizes, depth reconstruction constants, the screen-space shadow dispatch list, SSS kernels and the profile table. It owns no GPU resource.
2. **One constant block per view, defined in C** (`ages_sslight_gpu_constants`, only `f4`, `u4` and `m4` fields), with the HLSL twin generated from the header, as in `sky`.
3. **Our own view space.** x right, y up, z forward (positive depth), left-handed. The host passes `camera_relative_to_view` into it, so no shader assumes an engine's view or world axes.
4. **Plug into URP's existing inputs where it has them**, so stock Lit materials work: AO goes to `_ScreenSpaceOcclusionTexture`, sun shadows into the screen-space main-light shadow texture. SSR and SSS need passes of our own.
5. **No RANGE entry points, no ABI addition.** The CPU work per view is microseconds.
6. **Sun shadows use Bend Studio's compute technique** (Apache-2.0, as shipped in UE); local lights use UE's short ray march.
7. **SSS is separable first** (Jimenez and Gutierrez), Burley normalized diffusion second (M5).
8. **Each effect is switched on its own.** Using GTAO alone costs nothing for the others.

## 1. Milestones

| M | Content |
|---|---|
| M1 | Hi-Z pyramid; GTAO (horizon search, integrate, spatial filter, temporal filter, depth-aware upsample); URP AO hook; settings, presets, hot-swap |
| M2 | Screen-space shadows: Bend for the sun, ray march for up to 3 local lights; URP main-light shadow hook |
| M3 | SSR: tile classification, Hi-Z ray march with 4 quality tiers, previous-frame colour reprojection, temporal filter, composite over the probe reflection |
| M4 | Separable SSS: profiles, kernel and transmission tables, diffuse capture pass, two-pass blur, recombine |
| M5 | Burley normalized SSS; SSR tiled indirect dispatch; half-resolution SSR; performance presets |

**Left out, and why**

| Item | Why |
|---|---|
| Screen-space diffuse GI (`SSRTDiffuseIndirect.usf`) | Row 23 does not list it; indirect light belongs to row 29 (`gi`). Easy to add later on the same Hi-Z and ray caster |
| UE's screen-space denoiser (`Shaders/Private/ScreenSpaceDenoise/`, `ScreenSpaceDenoise.cpp`, about 8k lines) | Serves ray tracing and SSGI. SSR and GTAO get a small temporal filter instead |
| UE's old SSAO | URP already ships SSAO |
| Capsule shadows, distance-field AO and shadows, hair strand paths, water reflections, mobile paths, Substrate | Other systems or renderer features Unity lacks |
| Lumen screen traces, virtual shadow map marking | Row 29; `vsm` is its own system |
| HZB occlusion queries (`HZBOcclusion.usf`) | Culling, not lighting |
| `Random.ush` and the blue-noise texture | Third-party or Epic content (as in `sky` §13). Our own hash and interleaved gradient noise |

## 2. Port map

Legend: **PORT** algorithm ported and renamed. **ADAPT** ported and restructured. **OWN** our code. **SKIP** not used. Paths are under `Engine/`.

### 2.1 CPU (`native/systems/sslight/epic/`)

| UE 5.9 source | Decision | What is taken |
|---|---|---|
| `Source/Runtime/Renderer/Private/CompositionLighting/PostProcessAmbientOcclusion.cpp` (`GetGTAOShaderParameters`, GTAO console variables) | PORT | 6 rotations (60, 300, 180, 240, 120, 0 degrees), 4 step offsets, thickness blend, falloff scale and bias, angle count, FOV scale |
| `.../CompositionLighting/CompositionLighting.cpp` | ADAPT | Pass order and conditions only |
| `Source/Runtime/Renderer/Private/ScreenSpaceRayTracing.cpp` | ADAPT | SSR quality selection (`GetSSRQualityForView`), intensity and roughness fade constants, tile classification sizes |
| `.../Shadows/bend_sss_cpu.h` (`Bend::BuildDispatchList`, Apache-2.0) | PORT to C | Dispatch list from the light's clip position, wave size 64, at most 8 dispatches |
| `.../Shadows/ScreenSpaceShadows.cpp` | ADAPT | Intensity modes, surface thickness 0.005, fade start and length |
| `.../PostProcess/PostProcessSubsurface.cpp`, `SubsurfaceTiles.cpp` | ADAPT | Scale, half-res rule, sample counts per quality |
| `Source/Runtime/Engine/Private/Rendering/SubsurfaceProfile.cpp`, `BurleyNormalizedSSS.cpp`, `Classes/Engine/SubsurfaceScatteringMath.h`, `SubsurfaceProfile.h` | PORT | Profile fields and defaults, the mirrored Burley-profile kernels (13, 9 and 6 samples; UE 5.9 builds the separable filter's kernels from the Burley profile too), transmission profile, the 66-texel profile row |
| `Source/Runtime/Engine/Private/Scene.cpp`, `Classes/Engine/Scene.h` | ADAPT | Defaults and clamps: AO radius 200 cm, power 2, bias 3, quality 50, fade distance 8000 cm and radius 5000 cm, temporal weight 0.1; AO intensity 0.5; SSR intensity 100, quality 50, max roughness 0.6 |

### 2.2 GPU (`Packages/com.twest.ages.sslight/Shaders/EpicDerived/`)

| UE 5.9 source (lines) | Decision | Notes |
|---|---|---|
| `Shaders/Private/HZB.usf`, `HZB.ush`, `HZBTracing.ush` (650) | PORT | Closest and furthest depth mips; hierarchical trace |
| `PostProcessAmbientOcclusion.usf`, GTAO entry points only (lines 700 to 1963) | PORT | `HorizonSearchCS`, `GTAOInnerIntegrateCS`, `GTAOCombinedCS`, `GTAOSpatialFilterCS`, `GTAOTemporalFilterCS`, `GTAOUpsample`; thickness heuristic and variance clipping on |
| `SSRT/SSRTReflections.usf`, `SSRTRayCast.ush`, `SSRTPrevFrameReduction.usf`, `SSRTTileClassification*` (1800) | ADAPT | Quality 1: 8 steps, 1 ray. 2: 16, 1. 3: 8, 4. 4: 12, 12 (one ray of up to 24 steps below roughness 0.1). GBuffer reads become binding macros; water, Substrate and denoiser outputs removed |
| `ScreenSpaceShadowRayCast.ush`, `ScreenSpaceShadows.usf` (310) | ADAPT | Local-light ray march and the Bend wrapper |
| `bend_sss_gpu.ush` (600, Apache-2.0) | ADAPT | Needs SM 5.0 variants of the wave intrinsics (`WAVE_SIZE` 64 thread group, early-out optional) |
| `SeparableSSS.ush` (370, BSD-style, Jimenez and Gutierrez) | PORT | Keeps its notice; the credit line is also required in binary distributions (§10) |
| `PostProcessSubsurface.usf`, `PostProcessSubsurfaceCommon.ush`, `PostProcessSubsurfaceTile.usf`, `SubsurfaceProfileCommon.ush` | ADAPT | Setup, tile classification, separable passes, recombine |
| `SubsurfaceBurleyNormalized.ush`, `BurleyNormalizedSSSCommon.ush` | ADAPT, M5 | A reduced kernel, `SssBurleyCS`, is written; mips, adaptation and accumulation are not |

**Written  (uncompiled).** HZB (one mip per dispatch), GTAO, SSR trace, tiers, tiles and our temporal filter, Bend and ray-march shadows, separable SSS setup, blur and recombine. Not ported: SSR previous-frame reduction (SSR samples the previous colour directly; the reduction serves SSGI), subsurface tile classification and mips, the full Burley path (M5; only the reduced `SssBurleyCS` is written). Transmittance is applied by materials and belongs .

## 3. Folders

```
native/systems/sslight/
  CMakeLists.txt                       A  (same shape as sky's)
  include/ages/ages_sslight.h          ours
  epic/internal/ages/epic/ages_sslight_epic.h   ours (derived)
  epic/sslight_gtao.c  sslight_ssr.c  sslight_shadows_bend.c  sslight_sss.c  sslight_defaults.c   A
  src/sslight_plugin.cpp  sslight_frame.cpp  sslight_state.cpp  sslight_internal.hpp   A
  tests/pure_math.cpp  plugin.cpp      A
native/hosts/cli/scenarios_sslight.c   C
scripts/gen_sslight_hlsl.py, check_sslight_axes.sh, check_sslight_shaders.sh   C
Packages/com.twest.ages.sslight/
  ShaderLibrary/Generated/ages_sslight_constants.g.hlsl   C (generated, committed)
  ShaderLibrary/                       B  (our bindings, noise, temporal filter: MIT)
  Shaders/EpicDerived/                 B
  Shaders/Unity/  Runtime/  Editor/  Samples~/   D
```

## 4. C ABI

Full text in `ages_sslight.h`. Handles: `ages_sslight_view` (per camera), `ages_sslight_profile` (one SSS profile). Table `ages_sslight_api`:

| Group | Functions | Marking |
|---|---|---|
| Defaults | `default_settings(preset)`, `default_profile` | ANY |
| Views | `view_create`, `view_destroy` / `view_info` | MAIN / READ |
| Settings | `set_settings` / `get_settings` | MAIN / READ |
| Profiles | `profile_create`, `profile_update`, `profile_destroy` / `profile_table` | MAIN / READ |
| Frame | `build_frame` | MAIN |

`build_frame(view, input, out_frame, out_constants)`: input carries the camera (matrices, jitter, clip flags, sizes, frame index, pre-exposure) and up to 4 shadow lights; output carries dirty bits, pass bits, resource sizes, the history index, the profile table version and per-light dispatch lists (light 0 uses Bend when it is directional). All previous-frame matrices are kept by the library and re-based to the current camera in double.

Validation: handles by generation, `size`/`version`, finite floats, ranges clamped. Bad input returns an error and never crashes.

**State** (hot-swap): chunks `SSLV` (views: settings, frame counters, previous matrices and camera, history validity, last sizes) and `SSLP` (profiles). Histories are engine textures and survive a swap, so `DIRTY_*_HISTORY` is not raised by one.

## 5. Unity binding (`com.twest.ages.sslight`, namespace `Ages.ScreenSpace`)

**One renderer feature**, `AgesScreenSpaceRendererFeature` (URP RenderGraph), reading a Volume component for settings:

| When | Work |
|---|---|
| main thread, per camera | `build_frame`; upload constants; resize on `DIRTY_RESOURCES` |
| before opaques (forces the depth, or depth and normals, prepass) | Hi-Z; GTAO into `_ScreenSpaceOcclusionTexture` with keyword `_SCREEN_SPACE_OCCLUSION`; screen-space shadows combined with the cascade shadow into the screen-space main-light shadow texture; local-light factors into `_AgesContactShadows` |
| after opaques | SSS recombine; SSR trace, filter, composite; copy opaque colour for next frame's SSR |

- **AO** replaces URP's SSAO. The validator and the window warn when both are on.
- **SSR needs normals and smoothness.** Deferred: from the GBuffer. Forward and Forward+: normals from the prepass; smoothness is **not verified** to be there, so We check and, if not, adds an `AgesSurface` pass that writes it. The composite is `colour += F * a * (ssr - probe)`, where `probe` is the same reflection-probe sample URP used and `F` the environment BRDF; exact in Deferred, an approximation in Forward.
- **SSS needs diffuse light apart from specular.** Objects with an SSS material (our `AGES/Subsurface Lit` shader and a Shader Graph custom function) are drawn once more by a renderer-list pass with light mode `AgesSssDiffuse`, writing diffuse irradiance and the profile id. Recombine does `colour += (blur(diffuse) - diffuse) * albedo`.
- **Local contact shadows** need the material to sample `_AgesContactShadows`: provided as `AgesContactShadow(lightIndex, screenUV)` for custom shaders. Stock URP Lit shows sun shadows only.

**Components and assets:** `AgesScreenSpaceVolume` (Volume overrides), `AgesSubsurfaceProfile` (ScriptableObject), `AgesSubsurface` (component assigning a profile to renderers), `AgesContactShadowLight` (on a `Light`: length, intensity).

**Editor (`docs/EDITOR-UX.md`):** depend on `com.twest.ages.editor`, derive from `AgesWindow` and `AgesInspector`, no modal dialogs.

| Window or command | Path | Content |
|---|---|---|
| Screen-Space Debugger | `Window/AGES/Screen Space Lighting/Debugger` | Views of Hi-Z mips, AO, shadow factor, SSR rays and confidence, SSS diffuse and profile ids; pass timings; native sizes |
| Profile Editor | `Window/AGES/Screen Space Lighting/Subsurface Profile` | Profile fields, kernel curve plot, sphere preview |
| Set Up Scene | `Tools/AGES/Screen Space Lighting/Set Up Scene` | Adds the renderer feature and a Volume |
| Validate All | `Tools/AGES/Screen Space Lighting/Validate All` | `Validate(Object)` issues: SSAO also active, missing prepass, profile id overflow |
| Create | `Assets/Create/AGES/Screen Space Lighting/Subsurface Profile` | |

## 6. Dependencies on `main`

- `native/include/ages/ages_abi.h`, `ages_plugin.h`, `native/core` (host memory, handle pool, blob), `ages_add_system` (CMake), loader, `ages_host_cli`.
- `Packages/com.twest.ages` (system handle, hot swap, frame hook), `com.twest.ages.editor`, URP 17.
- `scripts/gen_bindings.py`: add `"sslight": ("sslight", "Ages.ScreenSpace")` to `SYSTEMS`. It finds every public header under `native/systems/*/include`, and **fails when the package folder is missing**, so the package skeleton and generated bindings must exist first.
- `sky` is the model for layout and the constants generator (`scripts/gen_sky_hlsl.py`). No link or run-time dependency on any other system; `vsm` shadows and ours combine only through URP's textures.

## 7. Axes and units

- Positions are in host space and units. Lengths in settings are **metres**; the library converts with `space.meters_per_unit`. UE centimetre defaults are divided by 100. SSS profile lengths stay in **centimetres** (suffix `_cm`), as UE stores them, so profile values carry over unchanged.
- UE shaders read view depth as `.z`; ours is also +z forward, so only world-axis literals need care. `check_sslight_axes.sh` greps derived files for `CM_`, `100.0` centimetre factors, `float3(0, 0, 1)` and `UpVector`, and wants `AGES-AXIS-OK` on each hit.
- Depth: the constants carry the device-z to view-depth coefficients computed from the host's `view_to_clip`, so reversed Z, GL clip and orthographic cameras need no shader variants.

## 8. Tests and validator

Native (`ctest`, prefix `ages_sslight_`). Written, none run: `pure_math` (GTAO rotation cycle, kernel normalisation, profile row, Bend dispatch limits, preset clamps), `plugin` (frames, histories, validation, profile table, state round trip, 10k damaged blobs), `bend_coverage` (every pixel of several screen sizes written, for lights on screen, off screen and behind), `depth_reconstruct` (reversed, forward, GL and orthographic matrices), `space_invariance`, and the CLI scenario for `ages_host_cli run|swaptest sslight`.

Shaders: every entry point compiled by the pinned DXC (`check_sslight_shaders.sh`), then Unity batch compile.

Unity batch validator `Ages.ScreenSpace.Editor.AgesScreenSpaceValidators.RunAll`, printing `AGES-PASS` or `AGES-FAIL`: `AoCornerDarker` (a box corner is darker than open floor), `AoFlatPlaneNoOcclusion` (AO >= 0.98), `ContactShadowUnderBox`, `SsrMirrorReflectsBox`, `SsrRoughSurfaceUnchanged`, `SssBlurPreservesEnergy`, `HotSwapNoPop` (max delta below 2/255), `UnitsInvariance`, `HeaderBindingSizes`, `NoNaN`, plus `AgesEditorAudit.Print` and `AgesWindowCapture.OpenEachWindow`.

## 9. Overlap with Unity

URP has SSAO only; no SSR, no screen-space sun shadows beyond its cascade resolve, no SSS (HDRP has all of them). The SSAO overlap is handled by replacing it (§5).

## 10. Licence, patents and names

- Derived code only in `native/systems/sslight/epic/` and `Shaders/EpicDerived/`, with the AGES derived-file header and Epic's two notice lines. Our files are MIT and never sit there.
- **Bend screen-space shadows:** Apache-2.0 (Copyright 2023 Sony Interactive Entertainment), per `bend_sss_gpu.tps`. Keep its notice in both ported files; copy the Apache-2.0 text to `third_party/bend_sss/LICENSE`; mark our changes. The copy comes from UE, so the files also stay under the derived-file rules.
- **Separable SSS:** keep the two-clause notice; binary distributions must show "Uses Separable SSS. Copyright (C) 2012 by Jorge Jimenez and Diego Gutierrez." (package `NOTICE.md` and the About window).
- We record each `.tps` it relies on in `docs/SOURCES.md` (`bend_sss_gpu.tps`, `bend_sss_gpu_edit.tps`, `bend_sss_cpu.tps`, `bend_sss_cpu_edit.tps`, `SeparableSSS.tps`).
- **Patents:** no open item for this system. The GTAO GPU part is one file, `Shaders/EpicDerived/AgesSslightAO.compute`.
- Names: `AgesScreenSpace*`, `ages_sslight_*`. No Unreal trademarks (and not "Substrate" or "Lumen"). "GTAO", "SSR" are generic technique names.

## 12. Risks

1. Smoothness in URP Forward (§5): may need our own surface pass.
2. Bend uses wave operations and 64-wide groups; the SM 5.0 path must drop them without changing results.
3. SSS needs our shader on the objects: stock materials get none.
4. SSR from last frame's colour lags one frame on fast motion; motion vectors reduce it.
