# Post-processing extras: design (ages_post)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **post** (`docs/dev/SCOPE-ALL.md` row 39). It adds to URP what its post stack lacks:

- **diaphragm depth of field** (a physical lens model with shaped bokeh, scatter and occlusion);
- **histogram auto exposure** (URP has none; local exposure needs it);
- **local exposure** (compresses highlights and shadows, keeps detail);
- **convolution bloom** (FFT convolution with a kernel image);
- **image-based lens flares**, with a lens dirt mask on the bloom.

URP keeps tonemapping, colour grading, its own bloom, anti-aliasing and motion blur.

Source pin: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**.

---

## 0. Decisions at a glance

1. **One small native library; most of the port is HLSL.** `ages_post` is the CPU half: validated settings, exposure and lens maths, per-view temporal state, resource sizes, one GPU constant block. The kernels live in the Unity package under `Shaders/EpicDerived/`, written engine-neutral.
2. **Settings are passed every frame.** `build_frame` takes the already-blended settings of one view. Blending belongs to the host (Unity: the Volume framework), so the library has no volume or priority system.
3. **One constant block per view, defined in C** (`ages_post_gpu_constants`). Only `float4`/`uint4` members, so the C layout is the HLSL cbuffer layout. `scripts/gen_post_hlsl.py` emits the HLSL twin (same approach as `gen_sky_hlsl.py`).
4. **No threads, no RANGE entry points.** Per-view CPU work is a few hundred arithmetic operations.
5. **Exposure state lives on the GPU.** The host reads it back late and passes it in as `last_exposure`; the library never blocks on a readback. A view with no exposure yet (new camera, scene load, play mode change, camera enable, cut) is sent with the camera-cut flag for six frames, so exposure starts at the target with no adaptation (`PostView.BeginFrame`).
6. **Never port FXAA or the motion-blur reconstruction** (SCOPE-ALL §2.3). No file under `Shaders/Private/MotionBlur/`, `Shaders/Private/FXAA*`, `PostProcessMotionBlur.*` or `PostProcessAA.*` is fetched or opened by any track.
7. **Unity: a URP RenderGraph renderer feature** that runs before URP's post processing, plus Volume components for authoring.

---

## 1. What has and hasn't been read

The design was first written without the renderer and shader files; the whole 5.9.0 source (commit 3eff677) was read afterwards. The table records how far each file was read.

| Status | Meaning |
|---|---|
| **ported** | read, and the part named in the last column is in `epic/` or `EpicDerived/` |
| **read in part** | the named functions were read |
| **present** | the file exists at that path; contents not read, so the row is still an expectation |

Also read: `Scene.h`, `Scene.cpp`, `SceneView.cpp`, `SceneRendering.cpp` (settings, defaults, clamps).

Facts verified from the read files, which the contract relies on:

- Convolution bloom settings are intensity, scatter dispersion, size, kernel texture, kernel centre UV, a pre-filter (min, max, multiplier; max < min disables) and a buffer scale (padding so the bloom does not wrap).
- Auto exposure has three methods (histogram, basic, manual); the histogram has 64 buckets.
- Local exposure has two methods, bilateral and fusion (marked experimental). It does anything only when a contrast scale or the detail strength differs from 1, or a contrast curve is set.
- Lens flares have 8 tinted ghosts; each tint's alpha is the ghost's position.
- Depth of field runs when the focal distance or the depth-blur radius is above 0.

---

## 2. Scope and milestones

| M | Content | Tracks |
|---|---|---|
| M1 | Contract, native library, settings, manual exposure (physical camera), package skeleton, Volume components | A, C, D |
| M2 | Histogram auto exposure and bilateral local exposure | A, B, D |
| M3 | Diaphragm DOF: setup, CoC tiles, reduce, gather (foreground and background), post-filter, recombine; bokeh shape LUT; scatter for bright highlights | A, B, D |
| M4 | Convolution bloom (kernel preparation, FFT, composite), dirt mask, lens flares | A, B, D |
| M5 | Polish: Petzval and barrel (cat's-eye) bokeh, focus-picking tool, debugger views, presets, hybrid-scatter tuning | all |

**Left out, and why**

| Item | Why |
|---|---|
| FXAA, motion-blur reconstruction | licence (SCOPE-ALL §2.3): never ported |
| Tonemapper, ACES, colour-grading LUT, SMAA, upscaling, TAA | URP has them |
| Sum-of-Gaussians bloom | URP's bloom covers it |
| Legacy mobile Gaussian DOF and bokeh DOF (`PostProcessDOF.*`, `PostProcessBokehDOF.*`, their settings such as focal region and blur sizes) | superseded by diaphragm DOF; URP has Gaussian and Bokeh DOF |
| Basic (downsample) metering, exposure fusion local exposure | smaller value; fusion is experimental. Histogram and bilateral first |
| Exposure compensation curve, local-exposure contrast curves | M5; Unity `AnimationCurve` evaluated by the binding into the scalar setting |
| Matte-box flags | M5 or later; rarely used |
| Neural post-process, lens distortion, film grain, chromatic aberration, vignette, HMD, material post passes, debug visualisation shaders | AI tooling, or URP has an equivalent, or engine plumbing |
| Mobile renderer paths, Substrate, hair-depth DOF, translucency-before-DOF split | renderer-bound |

---

## 3. Port map

Paths relative to `Engine/`. Legend: **PORT** into `epic/` (CPU) or `Shaders/EpicDerived/` (GPU); **ADAPT** port and restructure; **OWN** our code; **SKIP**. "Read?" is the status from §1.

### 3.1 CPU (`native/systems/post/epic/`, Track A)

| UE 5.9 source (`Source/Runtime/…`) | Read? | Decision | What we take |
|---|---|---|---|
| `Engine/Classes/Engine/Scene.h`, `Engine/Private/Scene.cpp` | **ported**: defaults and clamps | **ADAPT** | setting defaults and clamp ranges → `epic/post_defaults.cpp` |
| `Renderer/Private/PostProcess/DiaphragmDOFUtils.cpp` | **ported**: CoC and aperture models (`epic/post_lens.cpp`); dynamic CoC offset and matte box not taken | **PORT** | circle-of-confusion model (lens, sensor, squeeze, depth blur) |
| `Renderer/Private/PostProcess/DiaphragmDOF.{cpp,h}` (134 KB) | read in part (console-variable defaults) | **ADAPT** | gather sizes, ring counts, tile sizes, scatter budget, pass order; RDG plumbing skipped |
| `Renderer/Private/PostProcess/PostProcessEyeAdaptation.{cpp,h}` | **ported**: parameter setup (`epic/post_exposure.cpp`); compensation curve, meter mask, basic method not taken | **ADAPT** | exposure compensation, EV100 conversion, histogram range, adaptation speeds, local-exposure parameter setup |
| `Renderer/Private/PostProcess/PostProcessHistogram.{cpp,h}` | read in part (bilateral thread group and tile sizes) | **ADAPT** | dispatch sizes and bucket mapping |
| `Renderer/Private/PostProcess/PostProcessLocalExposure.{cpp,h}` | read in part (input resolution and grid tile, as quality defaults) | **ADAPT** | bilateral grid and blurred-luminance sizes |
| `Renderer/Private/PostProcess/PostProcessFFTBloom.{cpp,h}` | **ported**: transform size (`epic/post_bloom.cpp`); kernel preparation and passes not taken | **ADAPT** | FFT size selection, kernel placement, pre-filter, energy normalisation |
| `Renderer/Private/PostProcess/PostProcessLensFlares.{cpp,h}` | **ported**: ghost scale and colour (`epic/post_lens.cpp`) and the passes (URP, `AgesPostLensFlares.hlsl`) | **ADAPT** | ghost scales from tint alpha, bokeh quad sizes, threshold |
| `Renderer/Private/PostProcess/PostProcessWeightedSampleSum.cpp`, `PostProcessDownsample.cpp` | present | **PORT** only if the blurred-luminance pass needs them | Gaussian weights |
| `Renderer/Private/PostProcess/PostProcessing.cpp` | read in part (bloom, lens flare and local-exposure inputs) | read only | pass order and which buffers each effect reads |
| the rest of `PostProcess/` | — | **SKIP** | motion blur and AA are forbidden (§0.6); tonemap, upscale, visualisation, mobile are out of scope |

### 3.2 GPU (`Packages/com.twest.ages.post/Shaders/EpicDerived/`, Track B)

Every path below exists in the local source. Read and **ported** so far: `PostProcessHistogramCommon.ush` (adaptation, average luminance), `PostProcessHistogram.usf` (bucket weights) and `PostProcessEyeAdaptation.usf` (`EyeAdaptationCommon`), in `AgesPostExposureCommon.hlsl`. `PostProcessLensFlares.usf` is ported too (`AgesPostLensFlares.hlsl`), as are the local-exposure functions of `PostProcessHistogramCommon.ush` and `PostProcessLocalExposure.usf` (`AgesPostLocalExposure.hlsl`). The rest is **present**, not read.

| UE 5.9 source (`Shaders/Private/…`) | Decision |
|---|---|
| `DiaphragmDOF/DOFSetup.usf`, `DOFDownsample.{usf,ush}`, `DOFReduce.usf`, `DOFCocTileFlatten.usf`, `DOFCocTileDilate.usf`, `DOFCocTileCommon.ush`, `DOFCommon.ush` | **PORT** |
| `DiaphragmDOF/DOFGatherPass.usf`, `DOFGatherCommon.ush`, `DOFGatherKernel.ush`, `DOFGatherAccumulator.ush`, `DOFGatherTileSuggest.ush`, `DOFPostfiltering.usf`, `DOFRecombine.usf` | **PORT** |
| `DiaphragmDOF/DOFBokehLUT.usf`, `DOFVignetteCommon.ush` | **PORT** |
| `DiaphragmDOF/DOFHybridScatter{Common,Compilation}.ush`, `DOFHybridScatterCompilation.usf`, `DOFHybridScatter{Vertex,Pixel}Shader.usf` | **ADAPT** (indirect draw through our adapter) |
| `PostProcessHistogram.usf`, `PostProcessHistogramCommon.ush`, `PostProcessHistogramReduce.usf`, `Histogram.usf`, `PostProcessEyeAdaptation.usf`, `EyeAdaptationCommon.ush` | **ADAPT** |
| `PostProcessLocalExposure.usf` and the local-exposure functions in `PostProcessHistogramCommon.ush` (also used by `PostProcessTonemap.usf` and `PostProcessBloom.usf`) | **PORT** the function, not the tonemapper |
| `Bloom/*.usf`, `Bloom/BloomCommon.ush` | **PORT** (kernel preparation) |
| `GPUFastFourierTransform.usf`, `GPUFastFourierTransformCore.ush`, `GPUFastFourierTransform2DCore.ush` (driver: `Renderer/Private/GPUFastFourierTransform.cpp`) | **PORT** |
| `PostProcessLensFlares.usf`, `PostProcessBloom.usf` (composite with dirt only) | **PORT** |
| `FastMath.ush`, `Random.ush`, `SobolRandom.ush`, `MonteCarlo.ush` | **OWN**: never port (third-party code; see sky DESIGN §13). The DOF shaders include them, so their ports need our own replacements |
| blue-noise texture, default bloom kernel image, default bokeh textures | **OWN**: Epic content is not code we may take; we generate ours |

---

## 4. Folders

```
native/systems/post/
  CMakeLists.txt                   C   add it only together with the first sources (CMake globs systems/*)
  include/ages/ages_post.h         lead  public ABI (our code, MIT)
  include/post/post_core.h         lead  seam between the core (A) and the plugin (C); our code, MIT
  epic/post_*.cpp                  A   ported CPU code (EULA only)
  core/post_*.cpp                  A   our own maths where nothing is ported (added to SOURCES)
  src/post_plugin.cpp …            C   plugin, validation, frame glue, state
  tests/                           C (A adds core tests, one file each)
native/hosts/cli/scenarios_post.c  C
native/tests/headers/post_headers_check.c, check_post_headers.sh   C
scripts/gen_post_hlsl.py, check_post_shaders.sh                    B
Packages/com.twest.ages.post/
  ShaderLibrary/                   B   our bindings, random, fast maths, generated constants
  Shaders/EpicDerived/             B   ported kernels only
  Shaders/Unity/                   D   .compute / .shader adapters
  Runtime/ Editor/ Tests/ …        D
```

---

## 5. C ABI

Full text: `native/systems/post/include/ages/ages_post.h`. API 1.0, state schema 1, system name `post`.

| Group | Functions | Marking |
|---|---|---|
| Defaults | `default_settings`, `quality_preset`, `clamp_settings` | ANY |
| Quality | `set_quality` / `get_quality` | MAIN / READ |
| Views | `view_create`, `view_destroy` / `view_info` | MAIN / READ |
| Frame | `build_frame` | MAIN |
| Queries (editor, gizmos, plots, tests) | `camera_ev100`, `dof_coc_radius`, `local_exposure_curve` | ANY |

**Data.**

| Block | Contents |
|---|---|
| `ages_post_settings` | features, exposure, local exposure, depth of field, convolution bloom, lens flares: one resolved copy per view per frame |
| `ages_post_quality` | cost limits: gather divisor, rings, maximum CoC, scatter budget, FFT size limit |
| `ages_post_frame_input` | view and buffer sizes, horizontal field of view, depth decoding, frame index, delta time, last exposure |
| `ages_post_frame_output` | pass bits, dirty bits, resource sizes, exposure, CoC limits |
| `ages_post_gpu_constants` | what the shaders read; uploaded unchanged |

**Units.** Lens values keep photographic units (mm, f-stop, 1/s, ISO). Distances are metres (`_m`); the library converts with `space.meters_per_unit`. Exposure values are EV100. Luminance thresholds are the scene's linear units.

**Depth decoding** is declared by the host, not assumed: perspective `view_depth = 1 / (p0 * device_z + p1)`, orthographic `view_depth = p2 * device_z + p3`, in host units, positive in front of the camera. This covers reversed and standard Z.

**Axes.** The effects are screen-space: no world axis is used. Space invariance therefore means unit invariance only.

**Validation.** Handles carry generations; structs carry `size`/`version`; non-finite floats give `AGES_ERR_INVALID_ARG`; out-of-range values are clamped as UE clamps them, and `clamp_settings` reports which group changed so the editor can say so.

---

## 6. Threading, state, hot-swap

- All calls are MAIN, READ or ANY. No `parallel_for`.
- **State blob:** chunk `POSQ` (quality, required) and `POSV` (per view: handle, desc, frame counter, last sizes, last exposure, history validity). Written field by field.
- **After a swap:** handles keep their ids; GPU histories and the exposure buffer are engine-owned and survive. `DIRTY_RESOURCES` is raised only if a size changed; the bokeh LUT and the bloom kernel are rebuilt once (`DIRTY_BOKEH_LUT | DIRTY_BLOOM_KERNEL`), from the same inputs, so the image does not pop.

---

## 7. Unity binding (`com.twest.ages.post`, Track D)

**Dependencies on `main`:** `com.twest.ages` (loader, `SystemHandle`, hot-swap, bindings), `com.twest.ages.editor` (`Ages.EditorKit`), URP 17. No dependency on any other AGES system, and none depends on this one. `sky` and `vsm` run earlier in the frame and need no change.

**Authoring:** Volume components `Depth of Field (AGES)`, `Auto Exposure (AGES)`, `Local Exposure (AGES)`, `Convolution Bloom (AGES)`, `Lens Flares (AGES)`. URP's Volume framework does the blending. A `AgesBloomKernel` asset holds a kernel texture and its centre; a `AgesPostQuality` asset holds the quality block.

**Renderer feature** `AgesPostRendererFeature`, at `BeforeRenderingPostProcessing`, per camera:

1. `build_frame` on the main thread; upload the constant block.
2. Depth of field (before URP's TAA, so TAA also cleans DOF noise).
3. Luminance histogram → exposure buffer (late readback for `last_exposure`).
4. Local exposure bilateral grid and blurred luminance.
5. Apply exposure and local exposure to scene colour.
6. Convolution bloom, then lens flares, added to scene colour.
7. URP post processing (tonemap, grading) runs as usual.

The order against UE's own frame is to be checked against `PostProcessing.cpp` by Track B (in particular whether bloom reads exposed or unexposed colour). The feature warns, with a one-click fix, when URP's Depth Of Field or Bloom is also active.

**Editor** (follows `docs/EDITOR-UX.md`):

| Tool | Content |
|---|---|
| Volume editors | `VolumeComponentEditor` per component, grouped, units on every number, "calculated focal length" and "EV100" shown greyed. This is IMGUI: the Volume UI has no UI Toolkit form (EDITOR-UX rule 1's exception) |
| Inspectors | `AgesInspector` for `AgesBloomKernel` (preview, centre picker, energy readout, import checks with fixes) and `AgesPostQuality` |
| `Window/AGES/Post/Post Debugger` | histogram `PlotView`, exposure over time, local-exposure curve (from `local_exposure_curve`), CoC-over-distance plot (`dof_coc_radius`), resource sizes, GPU timings, `NativeLibraryStatus` |
| Scene view | focal-plane and near/far sharpness gizmos on cameras; a "Pick focus" `EditorTool` (click a surface, focal distance is set, with Undo) |
| Menus | `Tools/AGES/Post/Set Up Camera`, `GameObject/AGES/Post/Post Volume`, `Assets/Create/AGES/Post/…`, `[AgesTool]`, icons from `scripts/gen_editor_icons.py` |

**Sample** `Samples~/PostSample`: a night street (bright emissives for bloom, flares and bokeh) next to a bright doorway (local exposure), with a focus slider.

---

## 8. Tests and validator

**Native ctests** (`ages_post_*`):

| Test | Checks |
|---|---|
| `defaults` | every default and clamp against the `Scene.h`/`Scene.cpp` values, with line comments |
| `exposure` | EV100 from aperture, shutter and ISO against the photographic formula; manual exposure; bias doubling |
| `coc` | zero at the focal distance; sign in front and behind; monotonic; wider aperture gives larger CoC; focal distance 0 with no depth blur disables |
| `local_exposure` | identity when all scales are 1; compression above and below middle grey; detail preserved |
| `sizes` | FFT sizes are powers of two, within the quality limit, and cover view plus padding |
| `unit_invariance` | same scene at 1 unit = 1 m and 1 cm gives the same CoC and constants |
| `state_roundtrip`, `fuzz_state`, `validation` | as the other systems |
| CLI | `ages_host_cli swaptest post v1 v1 --frames 2000 --every 50`, scenario `scenarios_post.c` (focus pull, exposure change, resize, camera cut) |

**Unity batch validator** `AgesPostValidators.RunAll` (`AGES-PASS`/`AGES-FAIL`): `HeaderBindingSizes`, `AllOffIsIdentity`, `FocusPlaneUnchanged`, `ManualExposureMatchesCpu`, `DeltaKernelIsIdentity` (FFT round trip), `BloomEnergy`, `NoNaN`, `HotSwapNoPop`, `editor.audit`, `editor.windows`, `editor.undo`, plus `AgesWindowCapture` screenshots into `docs/editor-shots/`.

---

## 9. Licence and names

- Derived code only in `native/systems/post/epic/**` and `Packages/com.twest.ages.post/Shaders/EpicDerived/**`, each file with the AGES derived-file header and Epic's notices verbatim. Defaults and clamp ranges copied from UE count as derived.
- Package ships `LICENSE-UnrealEngine-EULA.md`, `NOTICE.md` and the fork notice (ARCHITECTURE §1a).
- Names: `AgesPost*`, `Ages.Post`, `ages_post_*`. No Unreal trademarks in names or UI.
- **Patents:** the EULA grants no express patent licence. Scatter-and-gather depth of field and FFT bloom should be in a freedom-to-operate review (SCOPE-ALL §2.1).
- No MPL, GPL or LGPL code is expected. Each track lists any `.tps` file next to what it ports.

## 10. Risks

1. **Algorithm files unread.** Sizes, formulas and pass order in this design may be wrong; the contract keeps them inside outputs and the constant block so most corrections don't change function signatures. A GPU block change before the first release is an ordinary edit (bindings and HLSL twin regenerate).
2. **DOF is the largest piece** (23 shader files, 134 KB of C++). Ship gather-only first, then scatter.
3. **GPU FFT cost and platforms:** needs compute and large intermediate textures; keep URP bloom as the low-end path.
4. **Exposure against URP's pipeline:** URP has no pre-exposure, so very bright physical light values may lose precision in 16-bit colour buffers.
5. **Unity compute pitfalls:** shader errors can pass silently and nested structs in cbuffers are unsafe; the generated block is flat per group and the validator checks for compile messages.

## 11. Work packages

A (native core), B (GPU kernels), C (plugin, tests, tooling), D (Unity).
