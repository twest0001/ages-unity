# Virtual shadow maps (`vsm`): design

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES). The sections below are the design; the status below is what was built.

**Status as built.** M1 to M4 are built: directional clipmaps with caching, panning and invalidation; mesh and VG cluster casters; static separation, per-page HZB and debug views; spot and point lights with the packed local-light mask and `AgesShadowsLocal.hlsl`; receiver masks; prefiltered distant pages. One combined Unity run (`VsmAcceptance.Run`, Linux, Vulkan, Radeon 8060S) passed every check except one timing target. Results: page pipeline 0 failures (with and without wave ops); acceptance 0 failures (screen shadows agree with ray casts at 255/256 points, local lights at 398 to 399/400; a still scene allocates 0 new pages; a hot swap invalidates 0 pages); casters 12/13. The native suite passes, including `swap_refusal`.

**Large triangles.** The cluster raster's large-triangle path was rebuilt along the lines of UE's per-page handling: a cluster's large triangles are collected and binned by the whole group (one page per thread), and each (triangle, page) tile is drawn by a 16 × 16 group that steps over the page in 16 × 16 blocks, with one page-table lookup per page and whole blocks skipped when the triangle misses them. The 40 × 40-page quad went from 6 to 12 ms to 1.33 ms (Radeon 8060S, RADV); casters 13/13.

Known gaps:
- Receiver masks and prefiltered distant pages are off by default. Prefiltered distant limits the pool to 4096 pages. The mesh caster cull has not been run on the GPU with receiver masks on.
- The acceptance check `layouts.bindings` compares 0 structs, so it proves nothing yet.
- Windows binaries are built and inspected, never run (§13 risk 8). VG surfaces do not receive VSM shadows until VG splits raster from resolve (§10).


**Contracts committed with this design** (ours, our own code, no Epic code):

| File | What |
|---|---|
| `native/systems/vsm/include/ages/ages_vsm.h` | C ABI of the native library `ages_vsm` (function table, every struct size-checked) |
| `Packages/com.twest.ages.shadows/Shaders/Contract/AgesVsmGpu.hlsl` | GPU twins of the ABI's GPU records, resource names, page-access entry points |
| `Packages/com.twest.ages.shadows/Runtime/Contracts/*.cs` | Unity seams: page pipeline ↔ frame driver ↔ caster backends, plus helpers on the generated structs |
| `Packages/com.twest.ages.shadows/Runtime/Generated/AgesVsm.g.cs` | C# bindings generated from the header by `scripts/gen_bindings.py` with the mapping `"vsm": ("shadows", "Ages.Shadows")` |

Checked: the header compiles under gcc/clang C11, g++/clang++ C++17 and `x86_64-w64-mingw32-gcc` with `-Wall -Wextra -Werror -pedantic -Wpadded`; it parses with the core track's `gen_bindings.py`, and the generated `layout_dump.c` builds and runs. The HLSL structs match the C layouts field by field (compiled as C++ with vector shims; no HLSL compiler in `ages-build`). The C# contracts and generated bindings compile against Unity 6000.7, URP 17.7 and the core `Ages.Runtime` with `-warnaserror` (Unity's bundled Roslyn, no editor).

---

## 0. What VSM is, and the one-paragraph plan

Every shadow-casting light gets a **16k × 16k virtual shadow map** (128 × 128 pages of 128² texels). Only pages that visible pixels actually need are backed by **physical pages** in a shared pool (one big `R32_UINT` texture array). Directional lights use a **clipmap**: one virtual map per level, level *L* covering radius 2^(L+1) around the camera, snapped to pages so it **pans** without re-rendering. Local lights use one map (spot) or six (point) with **8 mips**. Rendered pages are **cached** across frames and only re-rendered when a caster in them moves (**invalidation**); casters that keep still become **static** and go to a separate static slice so dynamic movement doesn't re-render them. Shading reads the page table and does **SMRT** (shadow-map ray tracing) filtering for soft shadows.

**Plan:** port it faithfully. In 5.9 almost all page work runs **on the GPU**, so most of the port is **HLSL** (portable, engine-neutral, EULA-only, in `Shaders/EpicDerived/`). The **native library** keeps the CPU part of UE's renderer code: clipmap placement, per-light cache entries, id allocation and remapping, invalidation work lists, static/dynamic tracking, light mobility, raster-view setup and resolution feedback. Unity gets a URP renderer feature that drives both and outputs, first, URP's **screen-space main-light shadow texture**, so every URP Lit shader (and VG's resolve) receives VSM shadows without shader changes.

**First milestone (ARCHITECTURE §8.7):** one directional light, clipmap, **VG casters only**, output as a screen-space shadow texture, with caching and panning working. Receivers: URP meshes. (VG surfaces as receivers need a small VG change, §9.)

---

## 1. Native vs shader: where UE 5.9 runs each piece

UE paths: `R/` = `Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/`, `S/` = `Engine/Shaders/Private/VirtualShadowMaps/`.

**Port as-is** = algorithm and constants kept, identifiers renamed, engine types swapped for ours. **Adapt** = the logic kept, its shape changed to plain data behind the C ABI or a neutral kernel interface. **Engine-side** = Unity binding code (ours). **Not ported** = replaced or out of scope.

### 1a. CPU code → native `ages_vsm` (`native/systems/vsm/epic/`)

| UE source | What it does | AGES |
|---|---|---|
| `R/VirtualShadowMapClipmap.cpp/.h` | Clipmap levels: radius 2^(L+1), `RadiiPerLevel` 4, snapping to pages, `CornerOffset`/`RelativeCornerOffset`, `PageOffset` for panning, Z range = radius × `ZRangeScale`, reversed-Z ortho projection, WPO threshold, coarse-level flags, `LodScale` / `ResolutionLodBias` from the view | **Port as-is.** View data from `ages_vsm_view_desc`; output projection records + raster views |
| `R/VirtualShadowMapCacheManager.cpp/.h` | Cache entries keyed by (view, light, type); cache keys (clipmap: light direction + first level; local: world-to-light + translation + distant flag); invalidate on key change, force, receiver-mask toggle, uncached↔cached; clipmap level update with 0.9 × radius guard band and `KEEP_PAGE` + page offset; unreferenced entries kept `MaxLightAge` frames; next-data build; invalidating-primitive collection (removed / updated / added); `CachePrimitiveAsDynamic` and the dynamic→static transition after `FramesStaticThreshold`; dynamic-resolution feedback (lerps, 10-frame raise delay, bias from allocation ratio) | **Port as-is.** Primitives = our casters (handle index = primitive id). GPU scene instance ranges = host caster instance ranges. Output = `ages_vsm_invalidation_item` lists and the dynamic-primitive bitset. Feedback = `submit_feedback` |
| `R/VirtualShadowMapArray.cpp/.h` (CPU parts) | Slot allocation (directional, local, then unreferenced), pool sizing (`PhysicalPagesX` from texture limit, `MaxPhysicalPages`, static slice), page-table sizing, `CalcTranslatedWorldToShadowUVMatrix`, `PackCullingViewId`, `InterpolateResolutionBias`, raster views for clipmaps and local lights with mip views (`ClipSpaceScale`), uniform constants | **Port as-is** for the maths and sizing; **adapt** the uniform buffer into the opaque 512 B `ages_vsm_frame_constants` and the resource list into `ages_vsm_resource_desc` |
| `Renderer/Private/Shadows/ShadowSceneRenderer.cpp/.h` | Local lights: conservative mip from screen size (`GetMipLevelLocal`), distant (single-page) mode, `AllocateVirtualShadowMapIds` | **Port as-is** |
| `Renderer/Private/ShadowSetup.cpp` (~1746) | Point-light cube faces: per-face directions and up vectors, perspective π/4, near 1, far = radius, the face-flip scale | **Port as-is** (only this piece) |
| `Renderer/Private/Shadows/ShadowScene.cpp` (~192) | Light mobility factor that ramps down over `LightActiveFrameCount` frames after a light stops moving | **Port as-is** |
| `InstanceCulling/InstanceCullingLoadBalancer.h` | Splits instance ranges into ≤ 64-instance work items | **Port as-is** (only the batching that the invalidation lists use) |
| `R/VirtualShadowMapArray.cpp` render-graph code, `R/VirtualShadowMapProjection.cpp` pass setup | Pass ordering, buffer creation, dispatch sizes | **Engine-side** (our `AgesVsmPagePipeline`, our code) using UE's order as the reference |
| Scene proxies, `FScene`, GPU scene, console variables, stats/`CSV`, `FPersistentViewId`, render-thread proxies | UE engine plumbing | **Not ported.** Cvars become `ages_vsm_config`; GPU scene becomes `ages_vsm_gpu_instance`; view ids become `ages_vsm_view` handles |

### 1b. GPU code → portable HLSL (`Shaders/EpicDerived/` unless noted)

| UE shader (`S/`) | Kernels | AGES | Milestone |
|---|---|---|---|
| `Shared/VirtualShadowMapDefinitions.h`, `VirtualShadowMapHandle.ush`, `VirtualShadowMapPageAccessCommon.ush`, `VirtualShadowMapPageCacheCommon.ush`, `VirtualShadowMapProjectionStructs.ush`, `VirtualShadowMapMaskBitsCommon.ush`, `VirtualShadowMapStats.ush` | Constants, handle, page-table encoding, page flags, projection-record reader | **Port as-is.** Bindings through macros; uniform buffer read from `_AgesVsmConstants` | M1 |
| `VirtualShadowMapPageMarking.usf/.ush` | `GeneratePageFlagsFromPixels`, `MarkCoarsePages`, `PruneLightGrid`, froxels | **Port.** Pixels from the URP depth (+ optional VG depth). Froxel and light-grid variants: M3 (local lights) | M1 / M3 |
| `VirtualShadowMapPageManagement.usf` | `GenerateHierarchicalPageFlags`, `PropagateMappedMips`, `PropagateFilterableRequests` | **Port** (filterable: M4) | M1 |
| `VirtualShadowMapPhysicalPageManagement.usf` (2066 lines) | `UpdatePhysicalPageAddresses` (next-data remap + pan), `UpdatePhysicalPages`, `PackAvailablePages`, `AppendPhysicalPageLists`, `AllocateNewPageMappings`, `ClearPageTable`, `SelectPagesToInitialize` / `InitializePhysicalPagesIndirect`, `SelectPagesToPostProcess` / `MergeStaticPhysicalPagesIndirect`, `UpdateAndClearDirtyFlags`, `InitPageRectBounds`, `SelectPagesForHZB…` / `BuildHZBPerPage(Top)`, `FeedbackStatus`, filterable-page kernels | **Port as-is.** This is the LRU, the allocator and the cache: it stays on the GPU. Feedback via async readback instead of UE's GPU message | M1 (HZB M2, filterable M4) |
| `VirtualShadowMapCacheInvalidation.ush`, `VirtualShadowMapCacheLoadBalancer.usf` | `InvalidateInstancePages`: per instance × shadow map, find overlapped pages in the previous frame's page table and set invalidate bits | **Port.** Instance bounds from `ages_vsm_gpu_instance`; work list from the native library | M1 |
| `VirtualShadowMapCacheGPUInvalidation.usf` | GPU-detected instance state changes (per-view instance state) | **Not in v1.** Our casters report changes from the CPU | later |
| `VirtualShadowMapPageOverlap.ush`, `VirtualShadowMapPerPageDispatch.ush` | Rect / HZB overlap tests used by culling and raster | **Port** (We consume) | M1 |
| `VirtualShadowMapBuildPerPageDrawCommands.usf` | Per-page instance culling and draw-command building for non-cluster meshes | **Port** (mesh casters) | M2 |
| `VirtualShadowMapCompactViews.usf`, `…ComputeExplicitChunkDrawsViewMask.usf` | View compaction for UE's cluster and instance-culling pipelines | **Not ported** (our caster backends cull per raster view directly) | — |
| `VirtualShadowMapProjection.usf`, `…ProjectionCommon.ush`, `…ProjectionDirectional.ush`, `…ProjectionSpot.ush`, `…SMRTCommon.ush`, `…SMRTTemplate.ush`, `…ScreenRayTrace.ush`, `…ProjectionFilter.ush`, `…TransmissionCommon.ush` | SMRT projection for directional and local lights, screen-space ray, normal bias | **Port.** Output: one shadow factor per pixel (directional); a packed mask for local lights (M3) | M1 / M3 |
| `VirtualShadowMapProjectionPCSS.ush` | PCSS alternative filter | **Port later** | M4 |
| `VirtualShadowMapProjectionComposite.usf`, `…CopyProjectionData.usf` | Composite into UE's shadow-mask texture; projection-data copy | **Adapt**: our own composite writes `_ScreenSpaceShadowmapTexture` (the port adapter); the copy kernel is replaced by an upload | M1 |
| `VirtualShadowMapThrottle.usf` | GPU perf-feedback per-light bias | **Later** (the native dynamic-resolution feedback covers pool pressure) | M4 |
| `VirtualShadowMapDebug.usf`, `…Visualize.ush`, `…FalseColor.ush`, `…DrawFalseColor.usf`, `…PrintStats.usf`, `…CopyStats.usf`, `Desaturate.usf` | Debug views and stats | **Port** the visualise modes and stats copy; on-screen print replaced by the editor window | M1 (stats) / M2 (views) |
| `…ShadowCasterBounds.usf` | Debug draw of caster bounds | **Not ported** (gizmos in the editor) | — |
| `VirtualShadowMapLightGrid.ush` | Local-light grid lookup for marking | **Adapt** to URP Forward+ cluster data, or our own grid | M3 |
| `Shaders/Private/ShadowDepthVertexShader.usf`, `ShadowDepthPixelShader.usf`, `ShadowDepthCommon.ush` (VSM paths) | Non-cluster raster: clip to the page, page-table lookup, `InterlockedMax` | **Port** the VSM paths only, into our mesh raster shader | M2 |
| `<virtual-geometry>/VGRasterizer.ush`, `VGWritePixel.ush`, `VGRasterizationCommon.ush`, `VGHZBCull.ush`, `VGCullingCommon.ush` | Cluster SW raster into VSM pages, HZB test | **Read only as reference.** The VG caster raster is **our own code** on VG's public buffers, so no Epic code sits near VG. Only the VSM page-write rule (`VirtualToPhysicalTexelForRendering`, `InterlockedMax(asuint(depth))`) is used, through B's page-access API | M1 |
| Helpers: `WaveOpUtil.ush`, `ThreadGroupPrefixSum.ush`, `MortonCode.ush`, `BitPacking.ush`, `ComputeShaderUtils.ush` | Wave ops, prefix sums, Morton | **Port** what the kernels include, into `EpicDerived/Common/` | M1 |

### 1c. Why not the shared `pagepool` library (deviation from ARCHITECTURE §7/§8)

ARCHITECTURE lists VSM as depending on a CPU `pagepool` (residency, LRU, invalidation). In UE 5.9 **physical page allocation, LRU and page invalidation are GPU kernels** (`VirtualShadowMapPhysicalPageManagement.usf`, `VirtualShadowMapCacheInvalidation.ush`); the CPU never sees which pages are resident. Moving them to the CPU would need a GPU→CPU readback of requests every frame (latency, stalls) and would diverge from the port. **Recommendation:** VSM does **not** depend on `pagepool` for residency; `pagepool` serves VG streaming, whose residency really is CPU-driven. The shared pool (`native/epic/pagepool`, built for `vt`) has a VSM domain, used only to give a shadow page store a reserved minimum when it shares a physical store with other users; no VSM code calls it today. The ARCHITECTURE row 7 "Depends on" should read "VG complete" only.

---

## 2. Libraries, folders and ownership

```
native/systems/vsm/include/ages/ages_vsm.h                    ours contract (ours)
native/systems/vsm/
  CMakeLists.txt
  src/            ours: ABI table, handles, state save/load, glue to ages_core, query
  epic/           EULA only: clipmap, cache manager, array setup, local lights, mobility, load balancer
  tests/          ours: unit tests, state fuzzing, hot-swap refusal (CLI scenarios in native/hosts/cli/scenarios_vsm.c)
Packages/com.twest.ages.shadows/                  Unity package (EULA notice: §8)
  package.json  README.md  LICENSE-UnrealEngine-EULA.md (copy)
  Shaders/
    Contract/AgesVsmGpu.hlsl                      ours contract (ours)
    EpicDerived/                                  ported HLSL (EULA only; D adds its raster ports in EpicDerived/Raster/)
    AgesVsmPageAccess.hlsl                        our wrapper exposing the page-access API to D
    Tests/                                        stubs and test kernels (ours)
  Runtime/
    Ages.Shadows.Runtime.asmdef
    Contracts/                                    ours contracts (ours)
    Generated/                                    gen_bindings.py output (do not edit; regenerate)
    Gpu/          AgesVsmPagePipeline (IAgesVsmPagePipeline), resources, .compute adapters in Gpu/Resources/
    Native/       Vsm (system handle and SharedStatic slot over the generated AgesVsm.g.cs table), VsmJobs
    Components/   AgesShadowLight, AgesShadowCaster, AgesShadowWorld
    Settings/     AgesShadowSettings (ScriptableObject)
    Feature/      AgesShadowsRendererFeature, frame driver, screen-shadow composite
  Casters/        Ages.Shadows.Casters.asmdef (mesh casters)
  Casters.Clusters/ Ages.Shadows.Casters.Clusters.asmdef (VG casters; references VirtualGeometry.Runtime)
  Editor/         inspectors, debug window, import tools, validators
  Tests/Gpu/  Tests/Casters/   batch-mode GPU validators (ours)
  Plugins/<os>/x86_64/   ages_vsm binaries (scripts/build.sh --install)
  Samples~/VsmTest/      test scene + validator
```

- `com.twest.virtualgeometry` is **never edited** by VSM tracks. VG is AGES's own original code, while VSM's derived code is ported from UE 5.9 under Epic's EULA, so the two never share a folder, an assembly or a branch. The cluster caster backend only **references** VG's public runtime assembly and includes `VGCommon.hlsl` (VG's code, unchanged) from its own **our-code** kernels.
- The package contains EULA-only code (`Shaders/EpicDerived/`) and loads an EULA-only binary, so it follows ARCHITECTURE §1a rules 3, 5, 6: shipped EULA copy, fork notice in `package.json`/README, C# binding source published free.

---

## 3. Data model

**Handles (stable, saved in the state blob):** `ages_vsm_light`, `ages_vsm_view`, `ages_vsm_caster`. Index+1 and generation, from `ages_core`'s handle pool. The **caster handle index is the "primitive index"** the GPU sees, so the dynamic-primitive bitset and the instance records agree without a translation table.

**Per-frame ids (not handles):** a **vsm id** is an `int32` slot in this frame's projection buffer and page table. Ids are repacked every frame (directional first, then local, then unreferenced entries that still hold pages). `ages_vsm_next_data[prev_id] = {flags, next_id, page_offset}` tells the GPU how to carry cached pages over, exactly as UE's `NextVirtualShadowMapData`.

**Native state:**

| Object | Holds |
|---|---|
| Config | `ages_vsm_config` (defaults converted from UE's cm-based cvars with `ages_space.meters_per_unit`, see below) |
| Light | desc, mobility history (frames since last move), per-light bias |
| View | desc, history (last origin, last frame rendered) |
| Caster | desc, instance range, static/dynamic state, `last_invalidated_frame`, pending event bits |
| Cache entry (per view × light) | UE's per-light cache entry: shadow-map entries per clipmap level / cube face / spot (cache key, previous vsm id, clipmap corner and page offset, `rendered_frame`, `last_referenced_frame`, uncached flags); keyed by (view handle, light handle, type) in an id-ordered map |
| Frame | pairs, id assignment, next data, projection records (368 B each), raster views, constants, invalidation queues for PRE/POST, dynamic-resolution state (current bias, frames-since-raise) |

**Units.** UE clipmap levels are absolute in centimetres (`FirstLevel` 6, `LastLevel` 22). AGES levels are absolute in **host units**: level *L* covers radius 2^(L+1) host units. `config_defaults()` converts: `L_host = round(L_cm + 1 + log2(0.01 / meters_per_unit)) - 1`. For metres (Unity): first level −1 (radius 1 m), last level 15 (radius 65.5 km). Every other distance in the config is host units, converted the same way.

**Conventions.** Absolute positions are `double` (CPU) or high+low float pairs (GPU), as UE's `FDFVector3` pre-view translation. Shadow clip space: y up, reversed Z, UV = (0.5 + 0.5x, 0.5 − 0.5y). Library maths uses `ages_space` only where handedness matters (look-at bases for light space). A mirrored light space in a right-handed host is harmless because raster and lookup use the same matrix; caster raster therefore uses **no back-face culling** in v1 (UE's VSM raster also renders two-sided for most casters).

**View input.** Only `view_to_clip[0]`, `[5]` (projection scale) and `[15]` (ortho) and the origin are used by the native code (clipmap centre, LOD scale, local-light mip estimates), so the host's projection convention (OpenGL-style in Unity, D3D elsewhere) doesn't matter.

**GPU resources (engine-owned, sized by `ages_vsm_resource_desc`):**

| Resource | Format | Default size (Unity, 2048 pages) |
|---|---|---|
| Physical pool | `Texture2DArray<R32_UINT>`, slices: 0 dynamic, 1 static | 16384 × 2048 × 2 = **256 MiB** (UE default 4096 pages: 512 MiB) |
| Page table, page flags, request flags | `Texture2D<R32_UINT>` (+ mips for flags) | ≈ 128 × 192 per full map + single-page strip; a few MiB |
| Physical page metadata, page lists (LRU, available, empty, requested) | structured / raw buffers | ≈ 0.2 MiB |
| Projection records | raw buffer, 368 B × slots | small |
| Per-page HZB (M2) | `Texture2DArray<float>` | ≈ 1/4 of one slice |
| Receiver masks (M2, optional) | 8 × 8 bits per page | small |

---

## 4. Frame flow

One VSM "frame" per **camera render** (Unity renders cameras one after another; each camera is an `ages_vsm_view`). Cache entries of other views survive as unreferenced entries, as UE does for multiple scene renderers.

| # | Step | Where |
|---|---|---|
| 1 | Sync lights, the view and casters (`light_update`, `view_update`, `caster_*`) | C# main thread → native MAIN |
| 2 | `begin_frame(pairs)` → frame info; if `RESOURCES_CHANGED`, `get_resource_desc` → `EnsureResources` | native MAIN → GPU |
| 3 | `invalidation_begin(PRE)` → N × `invalidation_range` jobs → `invalidation_end(PRE)` → items | native RANGE |
| 4 | `RecordInvalidation(PRE)`: GPU marks pages of removed/moved casters invalid in **last frame's** page data using the **old** instance records | GPU |
| 5 | Upload this frame's caster instance records (moved, added) | GPU upload |
| 6 | Same as 3–4 for POST (added and moved casters with **new** records; dynamic→static transitions use `FORCE_STATIC`) | native + GPU |
| 7 | `setup_lights_range` jobs over pairs → `commit_setup` (ids, next data, projection records, raster views, constants, dynamic bits) | native RANGE + MAIN |
| 8 | `BeginFrame` upload + `RecordPageSetup`: mark pages from depth, update physical pages via next data, allocate, clear/initialise, build page table, flags, rects | GPU |
| 9 | Each caster backend `RecordRaster` into the pool | GPU |
| 10 | `RecordPostRaster`: merge static into dynamic, per-page HZB, stats, feedback readback | GPU |
| 11 | `RecordProjectionDirectional` → screen-space shadow texture; global keyword on | GPU |
| 12 | `end_frame`; later `submit_feedback(readback)` when the async readback lands | native MAIN |

Invalidation ordering is UE's: removals and moves are processed **before** the scene update with old instance data, additions and moves **after** with new data, so a moved caster clears both the pages it left and the pages it entered.

---

## 5. The C ABI (`ages_vsm.h`)

Shape follows ARCHITECTURE §2: one exported `ages_plugin_get`, `ages_plugin_desc.api` → `ages_vsm_api` (31 functions, table starts with `size, version`), every function takes the context first and returns `ages_result`, every struct starts with `size, version` (except fixed GPU records and small pairs) and is checked with `AGES_ASSERT_SIZE`.

| Group | Functions | Thread class |
|---|---|---|
| Config | `config_defaults`, `get_config`, `get_resource_desc` | READ |
| | `set_config` | MAIN |
| Lights / views | `light_create/update/destroy`, `view_create/update/destroy` | MAIN |
| Casters (batched) | `caster_create/update/notify/destroy` (N per call) | MAIN |
| Frame | `begin_frame`, `invalidation_begin`, `invalidation_end`, `commit_setup`, `end_frame` | MAIN |
| | `invalidation_range`, `setup_lights_range` | RANGE |
| Outputs | `get_light_bindings`, `get_projection_records`, `get_next_data`, `get_raster_views`, `get_frame_constants`, `get_dynamic_primitive_bits` | READ |
| Feedback / tools | `submit_feedback`, `invalidate_all` | MAIN |
| | `get_stats`, `debug_dump` | READ |

- **Batching.** Casters are created, updated and destroyed in arrays. RANGE calls write invalidation items into the caller's view, bounded by `max_items_per_event × (end − begin)`; `invalidation_end` writes the merged list (static transitions, cleanup).
- **Opaque blobs.** Projection records (368 B) and frame constants (512 B) are produced by `epic/` code and consumed by `EpicDerived` kernels. Their layout never appears in a public header, so the public ABI stays our own code. `AGES_VSM_GPU_FORMAT` versions every GPU-side layout together; `query("gpu_format")` lets a host refuse a mismatched library.
- **query keys:** `gpu_format`, `projection_record_size`, `frame_constant_words`, `max_full_shadow_maps`, `max_single_page_maps`, `max_clipmap_levels`.
- **Capabilities:** `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT`. Not `DETERMINISTIC` in v1 (the outputs are deterministic in practice; certifying it needs the Linux/Windows blob comparison test).
- **Header location.** The header lives in `native/systems/vsm/include/ages/` (ARCHITECTURE §1; `gen_bindings.py` and `ages_add_system` look there), not `native/include/ages/`, which holds only the shared ABI. The include path is `ages/ages_vsm.h` either way.
- **Binding generator grammar.** No 2-D arrays (matrices are flat `float[16]` / `float[12]` with documented row order), one declaration per line group, `#define` constants only. `scripts/gen_bindings.py` needs one line added to its `SYSTEMS` map: `"vsm": ("shadows", "Ages.Shadows")` (core file).

---

## 6. GPU side: neutral HLSL + engine adapter

- **Ported kernels** (`Shaders/EpicDerived/…`) keep UE's file split and kernel names renamed to `AgesVsm…` style where they are entry points; UE's file-level notice line ("Use of this file is governed by the Unreal Engine End User License Agreement …") is kept **verbatim** under our derived-file header.
- **No engine macros** inside `EpicDerived`: resources are declared through binding macros (`AGES_VSM_TEXTURE2D_UINT(name)`, `AGES_VSM_RWBUFFER(type, name)`, …) defined by the adapter before including. UE's uniform-buffer reads (`VirtualShadowMap.X`) become reads from `_AgesVsmConstants` through accessor functions defined in one ported header (the layout `epic/` code writes).
- **Unity adapters** (`Runtime/Gpu/Resources/*.compute`, ours) are `#pragma kernel` + `#pragma require` lines, the binding macros, and `#include` of the neutral files. `#pragma use_dxc` where wave ops are needed (VG already relies on DXC).
- **Wave ops.** UE uses `WaveOpUtil.ush` with fallbacks; we compile the wave-op paths with DXC (SM 6.0) and keep UE's non-wave fallbacks behind a keyword for GPUs/APIs without them.
- **Atomics.** 32-bit `InterlockedMax` on `RWTexture2DArray<uint>` (depth as `asuint`, reversed Z). No 64-bit atomics needed (unlike VG's vis buffer).
- **Godot or other engines** compile the same `EpicDerived` + `Contract` files with DXC to SPIR-V and write their own adapter.

---

## 7. Threading

- Libraries own no threads (ARCHITECTURE §4). `invalidation_range` and `setup_lights_range` are the job entry points; everything else is MAIN or READ.
- **Unity:** a `[BurstCompile] IJobParallelFor` over pairs (setup) and over caster events (invalidation) calls the RANGE entry through the `SharedStatic` function table, batch size 8. Per-worker scratch (`worker_index`) is sized from `JobsUtility.ThreadIndexCount`. Fallback (ARCHITECTURE spike 0): the same entry from a non-Burst job, or inline on the main thread when there are fewer than 64 items (common: a handful of lights).
- RANGE calls never call back into the engine and write only to their own range of pair slots or to the caller's item view; `commit_setup` and `invalidation_end` merge in id order, so results don't depend on job scheduling.
- GPU work is recorded on the main thread inside the renderer feature (URP's RenderGraph recording thread).

---

## 8. Hot-swap

- **Survives:** everything in the native state. Chunks: `CFG ` (config), `LITE` (lights + mobility), `VIEW`, `CAST` (casters, static/dynamic state, last invalidation frame, pending events), `ENTR` (cache entries with keys, previous ids, clipmap offsets, frame stamps), `FRAM` (frame counter, last id assignment, dynamic-resolution state), `PEND` (queued invalidations). `CFG `, `CAST`, `ENTR` and `FRAM` carry `AGES_CHUNK_REQUIRED`.
- **GPU cache survives too.** Because the new image restores the same vsm-id assignment and cache entries, the next frame's `next_data` maps the old pages one-to-one and the pool is untouched. The binding re-uploads per-frame data as usual (it does every frame anyway).
- **Refused or reset:** if the new library's `gpu_format` differs from the loaded shaders, the binding refuses the swap (shaders must be reimported first) or, when the user forces it, swaps and sets `AGES_VSM_FRAME_DROP_ALL` on the next frame (cold cache).
- Swaps happen at a frame boundary (between `end_frame` and the next `begin_frame`). Feedback readbacks in flight are submitted to the new image; frame numbers continue.
- **Incompatible state is refused:** a library whose state schema the running one cannot read (or which cannot read the running one's) is refused at preflight or rolled back at state load; the old image keeps running with its state untouched and the loader logs why. Native test: `tests/swap_refusal.cpp` against a test-only schema-2 image.
- **Test:** the validator swaps mid-run on a static scene and checks that the next frame renders **zero** newly invalidated pages (`AGES_VSM_STAT_*_INVALIDATED_PAGES == 0`) and that the state-blob round trip (`save → load → save`) is byte-identical.

---

## 9. Unity binding (`com.twest.ages.shadows`)

### Components and assets

| Type | Kind | Role |
|---|---|---|
| `AgesShadowSettings` | ScriptableObject | Mirrors `ages_vsm_config` in metres and degrees (pool pages with a MiB estimate, clipmap first/last level shown as radii, coarse levels, biases, SMRT quality presets Low/Medium/High/Epic, caching on/off, static separation, HZB, debug) |
| `AgesShadowsRendererFeature` | `ScriptableRendererFeature` | Holds the settings, owns the page pipeline and caster backends, runs the frame driver per camera, writes the screen shadow texture |
| `AgesShadowWorld` | internal singleton (per domain) | Owns the native context, the light/caster registries (`IAgesVsmCasterRegistry`), per-camera views and the instance buffer |
| `AgesShadowLight` | `MonoBehaviour` on a `Light` | Opt-in per light (directional: on by default for the main light). Resolution bias, source radius / sun angle (URP has none), force-invalidate, dither scale |
| `AgesShadowCaster` | `MonoBehaviour` (optional) | Overrides for one renderer: invalidation mode (Auto / Always / Rigid / Static), often-moving. Without it, defaults come from the import rules below |

### URP integration

- **Main light (M1):** the feature's pass runs at `AfterRenderingPrePasses` (requests `ScriptableRenderPassInput.Depth | Normal`). After projection it binds `_ScreenSpaceShadowmapTexture` globally and enables `_MAIN_LIGHT_SHADOWS_SCREEN` for the opaque pass (the same contract URP's own screen-space shadows feature uses), then restores the keyword state. URP's own cascade pass is starved by setting the main light's **shadow rendering layers** to an unused layer, so URP still enables its shadow keywords but draws nothing. **Spike C0 confirms this** before anything else .
- **Local lights (M3):** a packed per-pixel mask (up to 4 VSM local lights per pixel via channel assignment, `get_light_bindings`) plus a Shader Graph custom function node and an HLSL include `AgesShadowsLocal.hlsl` for custom Lit shaders. URP's additional-light shadows stay available for unmodified shaders.
- **Every game camera (renderers and quality levels):** the Game view renders with the current quality level's URP asset and the renderer that camera names (its Renderer setting; the URP template has a PC and a Mobile renderer). The setup (`AgesShadowsSetup.SetUpScene`, the Hub step, the inspector Fix buttons) adds the feature to **every renderer of every URP asset**, not just the active one, and `Validate` lists each renderer without it, each URP asset with Use Rendering Layers off, and each Game camera that cannot use virtual shadow maps (its renderer lacks the feature, Render Shadows is off), each with a Fix button. At run time `AgesShadowStatus` records per camera whether virtual shadow maps were applied and, if not, why (shown in the debugger window). `VsmGameCameraCheck` renders the Game camera of the URP blank template (every quality level) with the sun's shadows off and with virtual shadow maps and compares the pictures; it also runs inside `VsmValidator`.
- **Virtual geometry scenes:** objects converted with "Use VG for this scene" keep their MeshRenderer switched off, so the mesh caster backend skips them on purpose and the cluster caster backend (one caster per `VGScene` instance) draws their shadows. The same check renders the open scene's Scene view camera, converts every VG renderer back and forth, and adds an instance that exists only in `VGScene` over a plane; each must show shadow in the projected mask. When the world has no casters at all, `Validate` says why (no VG casters loaded, no cluster data yet, or nothing casts) and offers a Rescan casters fix.
- **Transparent receivers:** v1 gives them no VSM shadow (screen-space only). M3's local-light include also exposes a direct per-position lookup (`AgesVsmSampleDirectional(worldPos)`) that transparents can call.

### Import pipeline from Unity data

| Unity data | Becomes | Rule |
|---|---|---|
| `Light` (Directional, shadows on) | `ages_vsm_light_desc` DIRECTIONAL | direction = `transform.forward`; source radius = tan(sun angle / 2) from `AgesShadowLight` (default 0.27°) |
| `Light` Spot / Point (M3) | SPOT / POINT | radius = `range`, outer cone = `spotAngle / 2` in radians, position as double |
| `Camera` (Game and Scene view) | `ages_vsm_view_desc` | origin = position, rotation and projection from `worldToCameraMatrix` / `projectionMatrix` (column-major), viewport in pixels; preview/reflection cameras: `TRANSIENT`, or skipped (they keep URP shadows) |
| `MeshRenderer` / `SkinnedMeshRenderer` (shadow casting ≠ Off) | mesh caster | 1 instance per renderer (current LOD of a `LODGroup`), `localToWorld`, mesh bounds; ShadowsOnly → cast but hidden; skinned → `DEFORMABLE` + `ALWAYS` |
| VG instances (`VGScene.Instances`) | clustered caster | 1 instance per VG instance, `user0` = VG instance index, local bounds from `VGInstance` |
| Static editor flags (`BatchingStatic`) | `AgesShadowCaster.invalidation = Static` hint | written by the editor import tool `Tools/AGES/Virtual Shadow Maps/Set Up Scene`, not read at runtime |
| `transform.hasChanged`, renderer enable/disable | `caster_update` / `caster_notify` / destroy | polled once per frame per registered renderer (batched); VG: diff of `VGScene.Version` + per-instance transform |

Terrain, particles and other renderers are not casters in v1.

### Editor tools

- **Settings inspector** with pool-memory estimate and clipmap radii in metres.
- **VSM debugger window** (`Window/AGES/Virtual Shadow Maps`): live stats (requested, cached, invalidated, empty pages; pool load; current global bias; overflow flags), the `debug_dump` text (lights, cache entries, casters with static/dynamic state), and buttons Invalidate All / Toggle Caching.
- **Debug views** in the feature: clipmap level, cached vs. uncached, static vs. dynamic, page age, physical pool contents (ported `VirtualShadowMapDebug.usf` / `Visualize.ush`).
- **About / EULA acceptance** comes from the core `com.twest.ages` package (ARCHITECTURE §1a).

### Native loading

The core binding package `com.twest.ages` owns the only `DllImport`, the loader and hot-swap. VSM follows its smart-objects pattern (`Packages/com.twest.ages.smartobjects/Runtime/Sobj.cs`): a static `Vsm` class with `SystemHandle<AgesVsmApi>("vsm", "com.twest.ages.shadows", AGES_VSM_API_MAJOR, VsmShared.Slot)`, a `SharedStatic<ApiSlot<AgesVsmApi>>` for Burst jobs, and a `HotSwap` participant that re-registers nothing (VSM has no host assets) but marks the GPU uploads dirty and checks `gpu_format` before a swap commits.

---

## 10. VG integration

- **VG as caster (M1):** our `AgesVsmClusterCasters` reads VG's public static buffers (`VGScene.ClusterBuffer`, `VertexBuffer`, `TriangleBuffer`, `InstanceBuffer`) and `VGCommon.hlsl` layouts, and runs **its own** per-raster-view cluster cull (orthographic LOD rule written by us: projected error = world error × `lod_scale`, since VG's rule is perspective-only) plus a software raster that writes through `AgesVsmVirtualToPhysicalForRaster` + `InterlockedMax`. Fine clipmap levels make triangles **large** in shadow texels (level −1 is 2 m across 16k texels), so the raster is two-level: triangles whose page-clipped bounds are ≤ 32 × 32 texels go one per thread; larger ones are binned into (triangle, page) tiles on an append buffer by the whole cluster group (one page per thread) and rasterised one tile per 16 × 16-thread group that steps over the page in 16 × 16 blocks (≤ 128² texels each), always clipped to the view's uncached page rect. One AGES caster per VG instance; VG changes are detected by polling `VGScene.Version` and instance transforms.
- **VG as receiver (after M1):** VG records cull, raster **and resolve** in one pass at `BeforeRenderingOpaques`, and its resolve already shades with URP's main-light shadows. It will pick up the VSM screen texture automatically **if** VG's depth exists before VSM marking/projection. **Request to the VG (a request, not a VG edit):** either split VG's pass so raster + HZB run at `AfterRenderingPrePasses` and resolve at `BeforeRenderingOpaques`, or add a public hook/event after raster. The VSM feature then also marks pages from VG's vis-buffer depth (`VGViewResources.VisBuffer`, public).
- **Fallback mesh:** until the cluster caster lands, VG's `fallbackMesh` shadow-only renderer works through the mesh caster path (M2), so VG content casts VSM shadows either way.
- **Optional VG request:** a `VGScene.Changed` event (instance added/removed/moved) to replace polling.

---

## 11. Test sample and validation

`Samples~/VsmTest/`, opened in batch mode only. Scene: a 200 m ground plane (URP Lit), a VG asset field (cluster casters), a few MeshRenderer casters (one static, one rotating, one skinned), one directional light, an orthographic debug camera and the main perspective camera on a scripted path.

Validator `Ages.Shadows.Editor.Tests.VsmValidator` (`-executeMethod`, logs `AGES-PASS`/`AGES-FAIL`):

| Check | Pass rule |
|---|---|
| Layouts | `AgesVsmConstants.CheckLayouts()`; native `query("gpu_format")` == shader `AGES_VSM_GPU_FORMAT` |
| Cache hits | static scene, still camera: after 3 frames, newly rendered pages = 0 |
| Pan without full invalidation | camera moves 10 m: rendered pages ≤ the pages entering the clipmap edge (no level re-render) |
| Local invalidation | rotating caster: invalidated pages ⊆ pages overlapping its old ∪ new bounds; others stay cached |
| Static promotion | caster stops moving: after `frames_static_threshold` it is static (dynamic bit clear) and lands in slice 1 |
| Reference agreement | screen shadow vs. CPU ray casts (`Physics.Raycast` toward the light from 256 sampled receiver points; colliders on all casters): ≥ 98 % agree, excluding penumbra pixels |
| Pool overflow | tiny pool (64 pages): no crash, overflow flag set, bias rises within 30 frames |
| Hot-swap | swap the native library mid-run (editor): zero invalidated pages the next frame; state blob round trip identical |
| Images | PNG captures of the debug views (`Library/AgesVsm/*.png`) |

Native tests: clipmap snapping and pan offsets, id stability and next-data correctness over scripted sequences, invalidation item counts, static promotion timing, dynamic-resolution feedback curve, state save/load round trip and fuzzed blobs. GPU kernel tests: per-kernel batch-mode tests with synthetic depth (page marking → expected request flags; allocation with a known LRU; invalidation of a known rect).

---

## 12. Milestones

| M | Scope |
|---|---|
| **M1** | Directional clipmap, caching + panning + invalidation, VG cluster casters, screen-space main-light shadows, stats |
| M2 | Mesh casters (per-page draw commands, HW raster window), static separation on by default, per-page HZB, debug views, VG fallback mesh |
| M3 | Spot and point lights, local-light marking (light grid), packed local-light mask + Shader Graph node, receiver masks |
| M4 | PCSS, filterable/prefiltered distant pages, GPU throttle, GPU instance-state invalidation |

---

## 13. Risks

1. **URP screen-space injection** (`_ScreenSpaceShadowmapTexture` + `_MAIN_LIGHT_SHADOWS_SCREEN` with URP's cascades starved) is not a public API; URP may re-enable or override it. Spike C0 first; fallback: render a 1-cascade URP shadow map of nothing and patch the keyword in our own copy of the forward lit include.
2. **Hardware raster into 16k virtual maps.** Unity RenderGraph raster passes need an attachment, and a 16k dummy target is too big. Plan: UE's 4 × 4-page raster window (512² dummy attachment, clip-space remap per draw) and per-page draw lists; risk of y-flip/viewport mistakes on D3D vs Vulkan. M2, not on M1's path: M1 uses the two-level compute raster for VG (§10), whose risk is speed on huge near-camera triangles; its tile queue has a fixed capacity and drops (with a stats flag) rather than overflowing.
3. **VG depth ordering**: VG surfaces can't receive VSM shadows until VG splits raster from resolve (§10) — needs VG.
4. **Memory**: pool 256 MiB (2048 pages × 2 slices) by default; 512 MiB at UE's default. Low-end GPUs need the 1024-page preset and caching off.
5. **Core infrastructure** (`ages_core`, the loader, `gen_bindings.py`, `ages_add_system`, the core Unity binding) is on `main` (resolved).
6. **No HLSL compiler in `ages-build`** (no dxc; Fedora clang lacks HLSL headers). Shader compile checks only run in Unity batch mode, so kernel iteration is slower.
7. **Wave ops / DXC on all Unity backends** (Vulkan on Linux, D3D12 on Windows); D3D11 users get the fallback paths or no VSM.
8. **Windows untested** here (no Wine, no Windows machine in the loop).
9. **Licensing hygiene**: VSM and VG must never share code or folders; reviewers must reject any `EpicDerived` include from VG and any VG edit by VSM tracks.
10. **`pagepool` mismatch** with ARCHITECTURE (§1c): needs the architect's ack.

---
