# Volume: design (`ages_volume`)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.
> Ported from the UE source (tag `5.9.0-release`, commit `3eff677`): the sampling and march shaders. The port map (§2) is checked against that source.

Awesome Game Engine Systems (AGES) system **volume** (`docs/dev/SCOPE-ALL.md` row 38):
sparse volume textures (tiled, streamed, animated 3D data) and a ray-marched renderer for
placed volumes (smoke, fire, explosions, clouds as objects), in the style of UE 5.9's
SparseVolumeTexture and heterogeneous volumes. URP has nothing like it.

Contracts:

| File | What it is |
|---|---|
| `native/systems/volume/include/ages/ages_volume.h` | Public ABI (our code, MIT): asset format, function table, streaming records, GPU records |
| `native/systems/volume/src/volume_internal.hpp` | Seam between tracks A, B and C (our code) |

## 0. Decisions

1. **The library is the CPU half.** It cooks sparse volumes, decides which tiles are resident,
   owns the page table contents, culls and sorts instances, and plans the lighting cache. The
   engine owns every GPU resource and every file.
2. **No tile data stays in the library.** A load request names a file range and a reserved
   atlas slot. The host reads the bytes, uploads them to that slot and reports completion. An
   in-memory asset uses the same path (the host answers from its own array).
3. **One page table buffer.** All page tables live in one `StructuredBuffer<uint>`. The library
   allocates ranges in it and emits `(index, value)` writes. A missing tile's entry points to
   the nearest resident coarser tile.
4. **Assets are registered per library context**, under a host-chosen 64-bit id, from the
   cooked file's metadata prefix. That fits the hot-swap rule that the host re-registers assets
   before `state_load` (ARCHITECTURE §3).
5. **Fixed volume material, no material graph.** Density, albedo, emission, temperature ramp and
   phase come from instance parameters plus a channel mapping. A shader hook
   (`AGES_VOLUME_MATERIAL`) lets a project supply its own function.
6. **No OpenVDB in the runtime.** The builder takes plain voxel blocks. M1 inputs are raw dense
   grids and procedural volumes. `.vdb` import is a later, separate editor tool (§13).
7. **`sky` is optional.** With `com.twest.ages.sky` installed the binding applies aerial
   perspective, height fog and sun transmittance to volumes. Without it, volumes still render.

## 1. Scope and milestones

| M | Content | Tracks |
|---|---|---|
| M1 | Cooked format, builder, mips; registration; resident streaming of a static asset; single directional light with direct shadow march; composite in URP | A, B, C, D |
| M2 | Budgeted streaming with LRU and coarse fallback; animated frames; lighting cache; point and spot lights | A, B, D |
| M3 | Volume shadows on opaque surfaces (Beer shadow map); emission and temperature ramp; sky integration; temporal upsampling | B, D |
| M4 | Overlapping volumes through a view-aligned voxel grid; adaptive volumetric shadow maps | B, D |
| M5 | `.vdb` importer; translucency ordering include; quality presets tuned | all |

## 2. Port map (UE 5.9 to AGES)

Paths are under `Engine/`, in the local checkout of `5.9.0-release` (commit `3eff677`). The
source is complete locally: do not fetch anything.

### 2.1 Ported (derived code, Unreal Engine EULA only)

| UE source | AGES file (under `Packages/com.twest.ages.volume/`) | What |
|---|---|---|
| `Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.ush` | `Shaders/EpicDerived/ages_volume_svt.hlsl` | Page entry decode, coarse-tile fallback rescale, bordered tile addressing |
| `Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesRayMarchingUtils.ush` | `Shaders/EpicDerived/ages_volume_raymarch.hlsl` | Transmittance and single-scattering march loops |
| `Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesComposite.usf` | `Shaders/EpicDerived/ages_volume_filter.hlsl` | Gaussian 3x3 filter of the upsampled march |

### 2.2 Compared with, not ported (our code does the same job)

| UE source | Finding | Our file |
|---|---|---|
| `Source/Runtime/Engine/Classes/SparseVolumeTexture/SparseVolumeTexture.h` | Tile 16, border 1: same as ours. | `ages_volume.h` |
| `…/Engine/Private/SparseVolumeTexture/SparseVolumeTextureData.cpp` (`GenerateMipMaps`) | 2x2x2 average, as ours. UE halves the page table (rounding down) until 1 page; we round up from voxels, so odd sizes can have one more mip. | `src/volume_builder.cpp` |
| `…/SparseVolumeTextureStreamingManager.{h,cpp}` | Slot priority queue reusing least recently referenced tiles, locked root tiles, per-mip request priorities, cap on pending requests. Ours has the same policies, much simpler. | `src/volume_pool.cpp` |
| `Source/Runtime/Renderer/Private/HeterogeneousVolumes/HeterogeneousVolumes.cpp` | Defaults: max 512 march steps, max distance 300 m, lighting cache mode 2, no downsample. Our presets are our own numbers. | `src/volume_frame.cpp` |
| `Shaders/Private/HeterogeneousVolumes/HeterogeneousVolumesRayMarchingTypes.ush` | Step size from the voxel size along the ray, raised when the step cap would be exceeded. Ours does the same. | march adapter |

### 2.2b Still to port (read these before extending the renderer)

| UE source | For |
|---|---|
| `HeterogeneousVolumesLiveShadingPipeline.usf` | Full RGB in-scattering lighting cache (ours caches one light's transmittance) |
| `HeterogeneousVolumesComposite.usf` | The bilateral and 5x5 filter modes, and filtering in a compute pass |
| `HeterogeneousVolumesBeerShadowMapUtils.ush`, `…AdaptiveVolumetricShadowMap*.ush` | Shadows between volumes and onto surfaces (M3) |
| `…FrustumVoxelGrid*`, `…VoxelGrid*` | Voxel grid path (M4) |

Not ported: `Source/Runtime/Renderer/Private/SparseVolumeTexture/*` (viewer only) and the
OpenVDB importer in `Source/Editor/SparseVolumeTexture`.

### 2.3 Left out, and why

| Left out | Why |
|---|---|
| Volume material graph and material shader permutations | Bound to UE's material compiler. Replaced by decision 5. |
| Hardware ray tracing path, path tracer volumes | URP has no ray tracing pipeline we can target. |
| Lumen, virtual shadow map, light function and Substrate paths | Other systems; `sky` and URP supply what we need. |
| Material baking ("preshading") pipeline | Exists to cache material graph results. Our material is cheap. |
| Debug viewer scene proxy | Replaced by our debugger window. |
| OpenVDB import | MPL-2.0 plus heavy dependencies, editor-only. See §13. |

## 3. Folders

```
native/systems/volume/
  include/ages/ages_volume.h            lead
  src/volume_internal.hpp               lead
  src/volume_asset.cpp, volume_builder.cpp, volume_pool.cpp        A
  src/volume_frame.cpp                                              B
  src/volume_plugin.cpp, volume_state.cpp, volume_validate.cpp      C
  epic/                                 A (sparse data), B (frame setup); derived only
  tests/                                A asset_*, pool_*; B frame_*; C the rest
  CMakeLists.txt                        C
native/hosts/cli/scenarios_volume.cpp   C
Packages/com.twest.ages.volume/
  Runtime/Generated/                    C (gen_bindings.py output)
  Runtime/, Editor/, Shaders/Unity/, Samples~/                      D
  ShaderLibrary/                        B (our HLSL)
  Shaders/EpicDerived/                  B (ported HLSL only)
```

## 4. Data model

**Sparse volume.** A virtual voxel grid of up to 2048³, cut into tiles of 16³ voxels. A stored
tile is 18³ (a one-voxel border on each side for filtering). Tiles that are entirely at the
fallback value are not stored. Each mip halves the voxel resolution until one tile covers the
volume. A tile has up to two attribute textures, A and B, each 1 to 4 channels of `UNORM8`,
`FLOAT16` or `FLOAT32`. A channel map says which channel is density, temperature, emission or
colour.

**Cooked file** (`AVOL`, little-endian): header, frame table, per-mip page tables, tile
directory, then tile payloads. Everything before the payloads is the **metadata prefix**
(`header.metadata_bytes`) and is all the library ever parses. Layout: `ages_volume.h`.
`header.content_hash` (FNV-1a 64 over the file after the header) decides whether resident tiles
survive a re-registration. The file is untrusted: every offset, count and size is checked.

**Objects.**

| Object | Handle | Holds |
|---|---|---|
| Asset | host `uint64` id (context-wide) | parsed metadata |
| World | `ages_volume_world` | quality, page buffer allocator, request queue |
| Pool | `ages_volume_pool` | one atlas for one format pair; slot table, LRU |
| Instance | `ages_volume_instance` | asset, pool, transform, material, frame |
| View | `ages_volume_view` | per-camera temporal state, lighting cache priority |

**Page entry** (`uint32`): atlas slot x, y, z (8 bits each, in tiles), source mip (4 bits),
resident flag (bit 31). `0` means empty.

**Residency.** The coarsest mip of every frame of a live instance is pinned. An instance is not
drawn until its pinned tiles are resident. Other tiles are requested by `view_build_frame` from
distance and projected voxel size, capped by `max_requests_per_frame` and `max_pending_bytes`,
and evicted least recently used. No GPU feedback pass in M1–M3.

## 5. C ABI

One function table, `ages_volume_api`, in `ages_volume.h`:

| Group | Functions | Marking |
|---|---|---|
| Quality | `quality_preset` | ANY |
| Builder | `builder_create`, `builder_destroy`, `builder_add_voxels`, `builder_finish` | MAIN |
| Assets | `asset_register`, `asset_unregister`, `asset_info` | MAIN / MAIN / READ |
| World, pools | `world_create`, `world_destroy`, `world_set_quality`, `pool_create`, `pool_destroy`, `pool_info` | MAIN (`pool_info` READ) |
| Instances | `instance_create`, `instance_destroy`, `instances_update` | MAIN |
| Views | `view_create`, `view_destroy`, `view_build_frame` | MAIN |
| Streaming | `stream_update`, `stream_complete`, `collect_page_updates`, `stats` | MAIN (`stats` READ) |

**Per-frame host order** (it matters for slot reuse):

1. `instances_update`, then `view_build_frame` for each view (this records tile demand).
2. `stream_update`: reserves slots, evicts, and returns load requests.
3. `collect_page_updates`: apply to the page buffer **before** any new tile upload. A slot is
   handed out again only after the write that removed its old entry has been returned.
4. Upload finished loads into their slots, then `stream_complete`. The next
   `collect_page_updates` makes them visible.

**GPU records** contain only `float4`, `uint4` and `float4x4`-sized rows, so the C layout is the
HLSL layout. Track B adds `scripts/gen_volume_hlsl.py` (copy the approach of
`gen_sky_hlsl.py`) to emit the HLSL twin; nobody hand-copies a layout.

Errors are `ages_result`. Every entry validates handles, sizes, versions and finite floats.

## 6. Threading

Libraries own no threads. Everything is MAIN or READ; there are no RANGE entry points. The
builder is offline work and may use `host->parallel_for` for mip generation and block
classification; results must not depend on the split. Per-frame CPU work is culling, sorting and
residency, which is small next to the GPU march.

## 7. Hot-swap

`AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC`. Order: the new image loads, the binding calls
`asset_register` again with the same ids, then `state_load` restores:

| Chunk | Contents |
|---|---|
| `VOLW` | worlds: desc, quality, frame counter, request id counter |
| `VOLP` | pools: desc, slot table (asset id, content hash, frame, mip, tile), LRU stamps |
| `VOLI` | instances: handle, desc |
| `VOLV` | views: handle, temporal state |

Page ranges are not saved: they are reserved again after the load. Atlas textures belong to the engine and survive, so resident tiles stay resident and nothing
pops. Requests in flight are dropped and their slots freed. A slot whose asset id is missing or
whose content hash differs is freed. The first `collect_page_updates` after a load rewrites the
whole page table (the binding treats GPU mirrors as dirty after a swap).

## 8. Axes, units, matrices

An asset has its own local space: voxel `(i,j,k)` is centred at
`origin_m + (i + 0.5, j + 0.5, k + 0.5) * voxel_size_m`, in metres, in the host's handedness.
The importer converts source axes; the runtime assumes none. The instance `ages_transform` is in
host units and the library converts with `space->meters_per_unit`. Camera positions are
`double`; GPU records are camera-relative. Matrices are `float[16]`, column-major, with the clip
convention declared per frame (`AGES_VOLUME_CLIP_*`).

## 9. Unity binding (`com.twest.ages.volume`, namespace `Ages.Volumetrics`)

The namespace and UI wording say "Volumetrics" so nothing collides with URP's `Volume`.

**Runtime**
- `AgesSparseVolumeAsset` (ScriptableObject): the cooked bytes. M1 keeps them in the asset;
  M2 moves payloads to a StreamingAssets file read with `AsyncReadManager`.
- `AgesSparseVolume` (component): asset, material parameters, frame playback, bounds gizmo.
- `AgesVolumetricsWorld`: one per loaded scene set, created on demand; owns the native world,
  pools (`Texture3D` atlases, page `GraphicsBuffer`) and the streaming loop.
- `AgesVolumetricsFeature` (URP 17 RenderGraph): lighting cache, march at reduced resolution,
  composite after opaques and sky, before transparents.

**Editor** (rules in `docs/EDITOR-UX.md`: UI Toolkit, `AgesWindow`, `AgesInspector`, no modals)

| Window or surface | Path | Content |
|---|---|---|
| Volumetrics Debugger | `Window/AGES/Volumetrics/Volumetrics Debugger` | pool occupancy, requests per frame, resident tiles per asset and mip, instance list, timings, swap status |
| Volume Importer | `Window/AGES/Volumetrics/Volume Importer` | raw dense or procedural source, channel map, preview slices, **Cook** |
| Inspectors | `AgesSparseVolume`, `AgesSparseVolumeAsset` | sections, `CookStatusView`, slice preview |
| Menus | `GameObject/AGES/Volumetrics/Sparse Volume`, `Component/AGES/Volumetrics/…`, `Assets/Create/AGES/Volumetrics/…` | |
| Scene view | bounds gizmo, box handles, drag an asset in to create a volume | |

**Sample** `Samples~/VolumetricsSample`: a procedural smoke column, an animated fireball, one
point light, an optional sky.

## 10. Dependencies (all on `main`)

`ages_core` (handle pools, hash map, arrays, blob reader), the loader, `com.twest.ages`,
`com.twest.ages.editor`; optionally `com.twest.ages.sky` through asmdef `versionDefines`. No
other system is required. `pagepool` (ARCHITECTURE §7) does not exist yet, so residency and LRU
live in this library.

## 11. Tests and the validator

Native ctests (names `ages_volume_<file>`): builder round trip (voxels in, tiles out, empty
tiles dropped, borders match neighbours); mip values; metadata fuzz (random corruption never
crashes); pool allocation, eviction and the slot-reuse order of §5; fallback entries after load
and eviction; frame culling, sorting and camera-relative precision at 100 km; space invariance
(same scene in Y-up and Z-up spaces gives the same records); state save, load, save is
byte-identical; invalid-argument sweep over every function. CLI scenario `volume` prints a hash
of requests, page writes and records over 600 frames, used by `swaptest`.

Unity validator `Ages.Volumetrics.Editor.AgesVolumetricsValidators.RunAll`, logging
`AGES-PASS` or `AGES-FAIL`: layout sizes against the native library; cook a sphere and register
it; tiles become resident within N frames; a rendered image is dark behind dense smoke and
unchanged outside the bounds; swap in the middle keeps residency; no leaked buffers.

Gates for derived code: `scripts/gen_volume_hlsl.py --check`, an axis grep like
`check_sky_axes.sh`, and a DXC compile of every entry point.

## 12. Licence and names

Our code is MIT. Anything written from UE source goes only in `native/systems/volume/epic/` or
`Packages/com.twest.ages.volume/Shaders/EpicDerived/` (C#: `Runtime/EpicDerived/`), with the
derived-file header and Epic's notices, and the package ships the EULA notice files as `sky`
does. No Unreal product names in identifiers or UI.

## 13. Third party and open decisions

- **None in M1–M4.**
- **`.vdb` import (M5).** OpenVDB is MPL-2.0, allowed unmodified in `third_party/`, but it brings
  TBB and compression libraries. Options: (a) a separate editor-only tool library that links it;
  (b) our own reader for the common float-grid subset. Recommendation: (a), decided at M5. List
  any `.tps` file found under the folders ported.
- **Patents.** The EULA grants no patent licence (SCOPE-ALL §2.1). Adaptive volumetric shadow
  maps and Beer shadow maps are published techniques; include them in a freedom-to-operate review.

## 14. Risks

| Risk | Mitigation |
|---|---|
| March cost in URP on mid-range GPUs | half or quarter resolution, step budget, lighting cache, presets |
| Streaming hitching with animated volumes | request next frame ahead, coarse fallback, byte budget |
| 3D atlas upload cost from Unity | batch uploads through a compute copy from a buffer |
| Port map wrong where unverified | tracks list and read the source first; the ABI does not copy UE types |
