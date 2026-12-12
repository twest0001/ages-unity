# Distance fields: design (ages_sdf)

Awesome Game Engine Systems (AGES), system **sdf**. It ports UE 5.9's **mesh distance fields** (per-mesh sparse signed distance fields, baked offline) and the **global distance field** (camera-centred clipmaps composited on the GPU), with soft shadows and ambient occlusion as the first consumers.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree.

| Contract | Who | What |
|---|---|---|
| `native/systems/sdf/include/ages/ages_sdf.h` | public ABI (our code, MIT) | function table, asset blob format, GPU records shared with HLSL |
| `native/systems/sdf/epic/internal/ages/epic/ages_sdf_epic.h` | internal, derived (EULA only) | C declarations of the ported CPU algorithms |

---

## 0. Decisions at a glance

1. **One library, `ages_sdf` (system `sdf`), package `com.twest.ages.sdf`.** CPU: baking, asset format, instances, CPU queries, brick-atlas and clipmap planning. GPU (host-owned): atlas upload, global SDF composite, shadows, AO.
2. **Baking is ours around a ported sampler.** UE bakes with Embree. We port the brick sampling, sign and quantisation rules and replace Embree with a **small BVH of our own** (closest point, first hit). No Embree in `third_party/`: it needs libstdc++, TBB or its own threads, and exceptions, which break the unload rules (ARCHITECTURE §3). Distances are exact point-triangle distances either way.
3. **Baking runs as RANGE jobs over bricks**, so the editor bakes on all cores with a cancel button. Libraries own no threads.
4. **Global SDF page decisions move to the CPU.** UE culls objects, allocates pages and manages the free list in GPU passes. We do that on the CPU (we hold the mesh SDFs, so a page that no surface can reach is rejected exactly). The GPU only composites pages and propagates the coarse mip. Deterministic, no readback, testable without a GPU.
5. **Axes and units come from `ages_space`.** Distance fields have no up direction; only the debug views read it. Distances are host units. UE's centimetre constants are converted with `meters_per_unit`.
6. **Hot-swap keeps handles, rebuilds GPU data.** The state blob holds meshes (their asset blobs), instances and view settings. Atlas, page table and clipmaps are marked fully dirty after a load.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Mesh SDF bake (sparse bricks, 3 mips, 8-bit), asset blob, mesh and instance registry, CPU distance/gradient/ray queries, Unity bake tool and asset, CPU ray-march preview |
| M2 | Brick atlas with distance-based mip streaming; GPU object records; global SDF clipmaps (scrolling, paged, staggered updates, coarse mip); HLSL sampling library; GPU debug views |
| M3 | Distance field soft shadows (one directional light) and ambient occlusion as URP screen textures |

**Out, and why:**

| Left out | Why |
|---|---|
| Heightfield distance fields (`GlobalDistanceFieldHeightfields.*`, landscape atlas) | Needs the terrain system (row 19), not on `main` |
| Coverage layer, expand-surface-scale tracing, object grid per page | Only the GI system (row 29) reads them; add them there |
| Mesh card representation | GI (row 29) |
| Skeletal meshes, vertex animation | UE has no mesh SDF for them either |
| Capsule shadows (`CapsuleShadowRendering`) | Needs physics-asset capsules; later, if wanted |
| Mip pack compression (`DistanceFieldMipPackCodec.h`), DDC, async compile queue, landscape and UObject glue | Engine asset pipeline; our blob is the asset |
| Embree | §0.2 |
| `Random.ush`, `ColorMap.ush`, `MiniFont*` | Third-party or debug only; never ported |

---

## 2. Port map (UE 5.9 → AGES)

**PORT** algorithm ported. **ADAPT** ported but restructured. **OWN** our code. **SKIP**. Paths relative to `Engine/`.

### 2.1 CPU

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Source/Developer/MeshUtilities/Private/MeshDistanceFieldUtilities.cpp` | **PORT** | Mip dimensions, brick bounds, 2×49 stratified hemisphere directions, sign by back-face count (> 25 % of directions), point query before rays, 8-bit encoding, empty-brick rejection, bounds padding, two-sided expansion |
| `.../MeshRepresentationCommon.{h,cpp}` | **ADAPT** | Sample generation and `bMostlyTwoSided` rule (≥ 1/4 of triangles) ported; the Embree scene is **OWN** BVH (`src/bvh.cpp`) |
| `Source/Runtime/Engine/Public/DistanceFieldAtlas.h`, `Private/DistanceFieldAtlas.cpp` | **ADAPT** | Brick constants and per-mip record. Build queue, DDC, UObject, landscape atlas SKIP |
| `Source/Runtime/Renderer/Private/DistanceFieldStreaming.cpp`, `Shaders/Private/DistanceFieldStreaming.usf` | **ADAPT** | Wanted mips by distance, brick allocator, indirection allocation, upload budget. The wanted-mip pass runs on the CPU |
| `.../DistanceFieldObjectManagement.cpp` | **ADAPT** | Object record packing (WorldToVolume, volume scale, bias) into our `ages_sdf_gpu_object` |
| `.../GlobalDistanceField.{h,cpp}` | **ADAPT** | Clipmap count/resolution/extent, page-granular scrolling, update regions, `GetUpdateFrequencyForClipmap`, min object radius, page atlas sizing, occupancy ratio. GPU culling and allocation become CPU code (§0.4) |
| `.../DistanceFieldShadowing.cpp`, `DistanceFieldObjectCulling.cpp`, `DistanceFieldAmbientOcclusion.cpp`, `DistanceFieldScreenGridLighting.cpp`, `DistanceFieldLightingPost.cpp` | **ADAPT** (M3) | Constants and culling rules only; URP owns the passes |

### 2.2 GPU (`Packages/com.twest.ages.sdf/Shaders/EpicDerived/`, all ours)

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Shaders/Private/DistanceFieldLightingShared.ush`, `MeshDistanceFieldCommon.ush` | **PORT** | `SampleSparseMeshSignedDistanceField`, gradient, distance to object (indirection buffer path only, `OFFSET_DATA_STRUCT 0`) |
| `Shaders/Private/DistanceField/GlobalDistanceFieldShared.ush`, `GlobalDistanceFieldUtils.ush` | **PORT** | Page table and page atlas addressing, wraparound UV, sphere trace |
| `.../GlobalDistanceFieldCompositeObjects.usf`, `GlobalDistanceFieldMip.usf` | **ADAPT** | Page composite from CPU object lists; coarse mip propagation |
| `Shaders/Private/DistanceFieldShadowing.usf`, `DistanceFieldShadowingShared.ush` (M3) | **ADAPT** | Cone-traced soft shadow against culled mesh SDFs and the global SDF |
| `Shaders/Private/DistanceFieldAOShared.ush`, `DistanceFieldScreenGridLighting.usf`, `DistanceFieldLightingPost.usf` (M3) | **ADAPT** | Screen-grid cone AO and its history filter. Not yet fetched |

**How far this map is verified.** File names come from the 5.9.0 tree listing. Content:

| Read | Files |
|---|---|
| In full | `MeshDistanceFieldUtilities.cpp`, `DistanceFieldAtlas.h`, `MeshRepresentationCommon.h`, `GlobalDistanceField.h`, `MeshDistanceFieldCommon.ush` |
| In part | `MeshRepresentationCommon.cpp`, `GlobalDistanceField.cpp` (cvars, clipmap and page functions), `GlobalDistanceFieldShared.ush`, `GlobalDistanceFieldUtils.ush` (trace), `GlobalDistanceFieldCompositeObjects.usf`, `GlobalDistanceFieldMip.usf`, `DistanceFieldLightingShared.ush`, `DistanceFieldStreaming.{cpp,usf}` (settings and wanted mips), `DistanceFieldObjectManagement.cpp` (object upload), `DistanceFieldShadowingShared.ush` (object cone trace) |
| **Not read: map unverified** (all M3 or SKIP) | `DistanceFieldAtlas.cpp`, `DistanceFieldShadowing.{cpp,usf}`, `DistanceFieldObjectCulling.{cpp,usf}`, `DistanceFieldAmbientOcclusion.cpp`, `DistanceFieldScreenGridLighting.{cpp,usf}`, `DistanceFieldLightingPost.{cpp,usf}`, `DistanceFieldAOShared.ush`, `DistanceFieldLightingShared.h`, `GlobalDistanceField.usf`, `GlobalDistanceFieldObjectGrid.ush`, `DistanceFieldVisualization.*`, `GlobalDistanceFieldUpdate.ush`, `GlobalDistanceFieldDebug.usf` |

The whole 5.9.0-release source is in the local UE 5.9.0 source tree (Source, Plugins, Shaders; no ThirdParty or binary assets), so nothing needs fetching. **`.tps` files under the ported folders have not been checked yet** (record them in `SOURCES.md` before any distribution).

---

## 3. Data model

### 3.1 Mesh distance field (from UE)

| Constant | Value |
|---|---|
| Unique voxels per brick edge | 7 |
| Stored voxels per brick edge | 8 (shared half-voxel border for trilinear filtering) |
| Object border | 1 voxel (gradients) |
| Narrow band | 4 voxels |
| Mips | 3; mip *n* has `ceil(mip0 / 2^n)` bricks per axis; the last mip is always resident |
| Voxel format | 8-bit unorm; `distance = v/255 * scale + bias` in volume space |
| Max indirection dimension | 1024 |
| Default density | 0.2 voxels/cm = **20 voxels/m** |
| Max resolution per mesh | 256 voxels (128 when resolution scale ≤ 1) |

**Volume space** is mesh-local space divided by the largest half-extent of the mesh bounds, so it lies in [-1, 1]. Samples are on voxel corners.

### 3.2 Asset blob (`ASDF`, our format)

`ages_sdf_asset_header` (magic, version, size, CRC-32, flags, bounds, mip count), then per mip an `ages_sdf_asset_mip` record, then each mip's indirection table (`uint32`, `0xFFFFFFFF` = empty) and brick data (512 bytes per brick). Little-endian, 8-byte aligned, no pointers. The blob is **untrusted**: every offset, count and index is checked on load.

### 3.3 Handles

| Handle | Is |
|---|---|
| `ages_sdf_scene` | one world of meshes and instances |
| `ages_sdf_mesh` | a registered asset (the library keeps a copy of the blob) |
| `ages_sdf_instance` | a placed mesh: transform (non-uniform scale allowed), flags, self-shadow bias |
| `ages_sdf_view` | one camera's atlas residency, clipmaps and temporal counters |
| `ages_sdf_bake` | one bake in progress (not saved in state) |

### 3.4 Global distance field (from UE)

| Setting | Default |
|---|---|
| Clipmaps | 4 (max 6), extent doubling per level |
| View distance (outer half-extent) | 200 m: half-extents 25, 50, 100, 200 m |
| Resolution | 128, rounded up to a multiple of 28 → **140** voxels per edge |
| Page | 7 unique voxels (8 stored); 20³ pages per clipmap |
| Page atlas | 128 × 128 × N pages; N from occupancy ratio 0.3 and the static/dynamic split |
| Influence range | 4 voxels |
| Coarse mip | clipmap resolution / 4 |
| Updates per frame | 2 clipmaps, outer ones at halving frequency |
| Smallest object | max(0.2 m, 0.5 voxel) radius |

Two cache layers as UE: **mostly static** (instances flagged static) and **full**, so moving an object recomposites only the dynamic layer.

The 200 m view distance is `UWorldSettings::GlobalDistanceFieldViewDistance`, 20000 cm (checked in `WorldSettings.cpp`).

---

## 4. C ABI

`ages_sdf.h` is the contract. Summary of the table:

| Group | Functions | Thread class |
|---|---|---|
| Defaults | `default_bake_settings`, `default_view_desc` | ANY |
| Bake | `bake_begin`, `bake_info`, `bake_run` (a range of bricks), `bake_finish`, `bake_read`, `bake_destroy` | OBJECT / RANGE (`bake_run`) |
| Scene | `scene_create/destroy`, `mesh_register/release/info`, `instances_create/destroy/update`, `scene_commit` | MAIN (info READ) |
| Queries | `query_distance`, `query_rays` | RANGE |
| View | `view_create/destroy`, `view_prepare` (plan a frame, return counts), `view_write` (fill host buffers), `view_stats` | MAIN |

Rules:
- Every exported function validates its inputs; NaN, stale handles and short buffers return errors.
- `bake_run` writes only the bricks of its range. Results do not depend on how the range is split.
- `scene_commit` rebuilds the instance tree. Queries and `view_prepare` see the last commit.
- `view_prepare` then `view_write` is one frame. `view_write` fails with `AGES_ERR_STATE` if the scene changed in between.
- Capabilities: `STATE_SAVE`, `BATCH_JOBS`, `DETERMINISTIC`.

**Frame output** (host buffers sized from `ages_sdf_frame_counts`): view constants, object records, asset-mip records, indirection updates, brick uploads (records plus 512-byte brick data), clipmap page-table updates, page-compose jobs and their object index list. The library writes brick bytes into the host's upload buffer, so the host never reads library memory.

---

## 5. Folders

```
native/systems/sdf/
  CMakeLists.txt                              A
  include/ages/ages_sdf.h                     ours
  epic/internal/ages/epic/ages_sdf_epic.h     ours (derived)
  epic/sdf_bake.cpp, sdf_sampling.cpp         A
  epic/sdf_streaming.cpp, sdf_objects.cpp, sdf_global.cpp   B
  src/sdf_plugin.cpp, sdf_internal.hpp, bvh.cpp, sdf_bake_task.cpp, sdf_asset.cpp,
      sdf_scene.cpp, sdf_query.cpp, sdf_state.cpp   A
  src/sdf_view.cpp, sdf_atlas.cpp, sdf_clipmap.cpp   B
  tests/                                      C
native/hosts/cli/scenarios_sdf.c              C
native/tests/headers/                         C
scripts/gen_sdf_hlsl.py, check_sdf_*.sh       C
Packages/com.twest.ages.sdf/
  Shaders/EpicDerived/                        B
  ShaderLibrary/ (ours)                       B
  ShaderLibrary/Generated/                    C (generated)
  Runtime/Generated/                          C (generated)
  everything else                             D
```

---

## 6. Unity binding

- **`SdfWorld`** (runtime component): owns the `ages_sdf_scene` and one `ages_sdf_view` per camera; batches instance changes once per frame; RANGE queries through Burst jobs.
- **`SdfOccluder`** component: references an `SdfMeshAsset`; flags (static, cast shadow, cast AO), self-shadow bias.
- **`SdfMeshAsset`** (`ScriptableObject`): the baked blob as bytes, the source mesh GUID and settings, a content hash to detect stale bakes.
- **URP:** a `ScriptableRendererFeature` with RenderGraph: brick upload (compute scatter into an R8 3D atlas) → indirection and page-table updates → page composite → coarse mip → shadows and AO → global textures `_AgesSdfShadow`, `_AgesSdfAO` and the sampling constants for user shaders.
- **User shaders:** `ages_sdf_sample.hlsl` (our include) exposes `AgesSdfSampleGlobal(positionWS)` and its gradient; a Shader Graph custom-function path and a VFX Graph note in the docs.
- No `DllImport` beyond the loader; swap handled by `SystemHandle<TApi>`.

---

## 7. State and hot-swap

Meshes are host-owned assets (`ARCHITECTURE.md` section 3): they belong to the context under host-chosen ids, are not saved, and are registered again into a new image before `state_load`, which answers `AGES_ERR_NOT_FOUND` for a missing one. The Unity binding uses a hash of the blob as the id.

Chunks: `SDFS` (scenes), `SDFI` (instances, per-slot generations), `SDFV` (view settings, frame index, clipmap scroll origins). Required: `SDFS`, `SDFI`. After load every view is "all dirty": the next frames re-upload bricks within the upload budget and recomposite all clipmaps (the finest first). A bake in progress is **not** saved; the binding holds off the swap while one runs (`SystemHandle.BeginWork`).

---

## 8. Dependencies

| Needs | For |
|---|---|
| `ages_core`, loader, ABI (on `main`) | everything |
| `com.twest.ages`, `com.twest.ages.editor` (on `main`) | binding, hot-swap, editor kit |
| URP 17 | renderer feature |
| `geom` (on `main`) | **not linked**. SCOPE-ALL lists it as a dependency; the host may use it to close or simplify meshes before baking |

`gi` (row 29) and `manylight` (row 30) will consume this system's atlas and global SDF.

---

## 9. Editor tools (`docs/EDITOR-UX.md`)

| Tool | Where | Content |
|---|---|---|
| Mesh Distance Field asset | `Assets/Create/AGES/Distance Fields/Mesh Distance Field`; context command on a Mesh | inspector: source mesh, density, resolution scale, two-sided, bake button, size and memory per mip, stale-bake warning with a Rebake fix, a slice preview |
| Baker window | `Window/AGES/Distance Fields/Baker` | drag and drop many meshes or prefabs, per-row status, `Progress` task with cancel, "bake all stale" |
| Debugger window | `Window/AGES/Distance Fields/Debugger` | atlas and page-atlas occupancy, resident mips, pages composited per frame, per-clipmap update frequency, swap status |
| Scene view overlay | `Overlay` | view modes: off, mesh SDF ray march, global SDF ray march, clipmap bounds, slice plane |
| Occluder inspector, gizmos | `Component/AGES/Distance Field Occluder` | SDF bounds, brick boxes; fix button when the asset is missing or stale |
| Menus | `GameObject/AGES/Distance Fields/World`; `Tools/AGES/Distance Fields/Add Occluders To Selection` | |

Icons for every type, UI Toolkit only, `AgesWindow`/`AgesInspector`, no modal dialogs. We write `docs/systems/sdf/EDITOR.md` first.

---

## 10. Tests and validator

**Native (ctest `ages_sdf_*`):**

| Test | Checks |
|---|---|
| `bake_sphere`, `bake_box` | baked distance vs analytic within 1 voxel inside the band; sign inside/outside |
| `bake_split` | one range = many ranges, byte for byte |
| `bake_limits` | plane (zero thickness), two-sided, huge scale, degenerate triangles, empty mesh |
| `asset_roundtrip`, `fuzz_asset` | blob load; corrupted blobs never crash |
| `query` | distance, gradient and ray hits under non-uniform scale and rotation |
| `bvh` | closest point and first hit vs brute force, 10k random queries |
| `streaming` | wanted mips, allocator never double-allocates, upload budget |
| `clipmap` | scrolling update regions cover exactly the exposed pages; update frequencies; page rejection never drops a page with a surface in range |
| `state_roundtrip`, `fuzz_state` | save/load, handles stay valid |
| `space_invariance` | Z-up right-handed cm vs Y-up left-handed m give the same field |

**CLI:** `ages_host_cli run sdf` and `swaptest sdf v1 v1` with matching hashes.

**Unity validator** (`Ages.Sdf.Tests.Validate.Run`, prints `AGES-PASS`/`AGES-FAIL`): `sdf.layout`, `sdf.bake`, `sdf.query`, `sdf.gpu_sample` (compute readback vs CPU query on the same points), `sdf.global` (global SDF readback vs analytic scene), `sdf.swap`, `editor.audit`, `editor.windows`, `editor.undo`.

---

## 11. Licensing

- Derived code only in `native/systems/sdf/epic/` and `Packages/com.twest.ages.sdf/Shaders/EpicDerived/`, with the AGES derived-file header and Epic's two notice lines kept verbatim.
- Our code is MIT and never includes a derived header, except `native/systems/sdf/src/` including its own `epic/` header, and Unity `.shader`/`.compute` adapters including `EpicDerived`.
- No third-party library is added.
- The package ships `LICENSE-UnrealEngine-EULA.md`, `NOTICE.md` and the fork notice.

## 12. Risks

| Risk | Mitigation |
|---|---|
| Our BVH makes baking slower than Embree | bricks are independent jobs; the point query alone rejects far voxels |
| GPU memory (brick atlas 1024×1024×256 texels at UE's cap, plus page atlas) | quality presets with smaller atlases; stats in the debugger |
| CPU page culling costs too much with many instances | instance tree; only dirty regions; measure in M2 |
| Sign errors on open meshes | same rule as UE; `bMostlyTwoSided`; inspector warning |
| Unity reversed-Z, depth reconstruction in M3 | adapters use URP's helpers, never hand-written depth math |

---

## 13. Later: automatic occluders never block the editor

Ticking Static on many objects used to add an occluder, create a distance field asset and look up the project's assets once per object, all on the main thread in one editor update. Now each reported object is one queued item (`SdfAutoOccluders.Queue`, an `AgesWorkQueue`): the queue waits until edits stop for 1 s, drops repeats, and runs at most 4 ms per update, with the asset writes of each slice inside one `StartAssetEditing`/`StopAssetEditing` pair. `SdfMenus.AssetFor` uses one index per batch and gives meshes with the same name, vertex count and bounds one shared field, so copies of a mesh inside a model are baked once. The bakes themselves already ran in job slices; they now share one "Distance fields" entry in Background Tasks (cancelling it cancels every bake), read each mesh once, and write each finished field in one asset-editing batch. Project Settings > AGES > Automatic background builds turns the waiting work off, and Build now runs it at once. EditMode test: `Ages.Sdf.Tests.AutoBackgroundTests`.
