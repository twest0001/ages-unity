# Runtime virtual texturing: design (ages_vt)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **vt**. A runtime virtual texture (RVT) is a very large texture over a world volume whose pages are rendered on demand on the GPU, kept in a fixed-size atlas and found through a page table. The main use is caching layered terrain materials, plus decals and roads, so a surface costs one lookup instead of many layers. URP has nothing like it (Unity's streaming virtual texturing is HDRP-only and streams from disk).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (§13).

| Header | Who | What it is |
|---|---|---|
| `native/systems/vt/include/ages/ages_vt.h` | public ABI (our code, MIT) | Function table, descriptions, frame input and output, page-render commands, page-table update records, the per-texture GPU constant block |
| `native/systems/vt/epic/internal/ages/epic/ages_vt_epic.h` | internal, derived (EULA only) | C declarations of the page map, request gathering and residency rules, and vt's wrappers over the shared page pool |
| `native/epic/pagepool/include/ages/epic/ages_pagepool.h` | internal, derived (EULA only) | The shared page pool: domains, budgets, LRU, frame planner |

---

## 0. Decisions at a glance

1. **The library is the page planner; the engine owns every GPU resource.** Feedback words go in. Page-render commands and page-table updates come out. The library never sees a texture.
2. **The page pool is a shared library, `native/epic/pagepool/` (`ages_pagepool`).** The UE page pool (`TexturePagePool`) is ported there with no dependency on `vt` types. Every slot carries a domain (virtual textures, virtual geometry streaming, virtual shadow maps, user) in its flag bits, lookups are per domain, and a domain can have a reserved minimum and a cap, so users can share one physical store without pushing each other out. `vt` is the `AGES_PAGEPOOL_DOMAIN_VT` user, through thin wrappers in `ages_vt_epic.h` that keep its names and limits. The library also has a frame planner (`ages_pagepool_plan_frame`) for CPU-driven residency such as geometry streaming: a priority list of wanted pages goes in, loads and evictions under a per-frame budget come out. VSM keeps its residency on the GPU (`docs/systems/vsm/DESIGN.md` §1c), so it uses the pool only to budget a shared store; world streaming keeps its own cell policy.
3. **One page table per virtual texture**, so no virtual address allocator. UE's RVTs default to a private page table too. The limit is 16 live virtual textures (the feedback word has 4 bits of table id, as UE).
4. **All layers of a texture share one physical page** (UE's default "single physical space"). One page-table layer, one pool slot per page.
5. **32-bit page-table entries only**, so a pool may be up to 256 × 256 pages. Slot 0 is reserved: entry 0 means unmapped.
6. **The engine renders pages in the same frame** before anything samples them, as UE does. There is no commit step. A page the engine could not render is given back with `pages_discard`.
7. **Feedback comes from a low-resolution pre-pass** in Unity (a second shader pass into an `R32_UInt` target, read back asynchronously), not from UAV writes inside URP's forward pass. The word format is UE's, so a UAV path can be added later without an ABI change.
8. **Page tables are written with raster draws** (the ported `PageTableUpdate` shader), because the coarse-to-fine order of the updates matters and raster order is guaranteed.
9. **MAIN and READ calls only.** The per-frame CPU work is small (a few thousand unique pages). No RANGE entry points and no `parallel_for`.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Pools, virtual textures, feedback, page requests, LRU, locked root pages, page-table updates. Unity: volume, writer objects, uncompressed `BaseColor` and `BaseColor_Normal_Roughness`, sampling include and a lit sample shader, debug view |
| M2 | Invalidation (dirty boxes, priorities), continuous update, residency mip bias, all fixed material types, GPU block compression (BC1/BC3/BC4/BC5), Unity Terrain writer |
| M3 | Editor debugger window, preload requests, anisotropy and trilinear options, Shader Graph custom-function nodes, hot-swap validation |
| later | Streamed low mips, adaptive page tables, UAV feedback, YCoCg layouts |

### What is left out, and why

| Left out | Why |
|---|---|
| Streaming virtual textures (disk tiles, transcode, upload cache, DDC, UDIM, builder) | A different producer with its own cooker. The row is *runtime* VT. The ABI is producer-neutral (the host fills pages), so a streaming producer can be written later without changing it |
| Streaming low mips of an RVT (`URuntimeVirtualTextureStreamingProxy`) | Needs that builder. Locked root pages give the fallback instead |
| Adaptive page tables (`AdaptiveVirtualTexture.*`) | Only for textures beyond 4096 pages a side |
| Shared address spaces and `FVirtualTextureAllocator` | One table per texture (decision 3) |
| Several physical groups per texture | Decision 4 |
| Lightmap VT, mesh paint VT, material cache VT, VT collections, VT adapter, virtual heightfield mesh | Other features that use VT. Not in this row |
| UE's material graph and the mesh draw pipeline of `RuntimeVirtualTextureRender.cpp` | UObject and renderer bound. Unity renders pages with its own shader passes |
| UObject, Blueprint, editor module, console commands, CSV and on-screen stats | Not runtime algorithms |
| `BlockCodingHelpers`, data builder, chunk manager | Streaming VT only |

---

## 2. Port map (UE 5.9 → AGES)

**PORT** = algorithm ported into `epic/` (CPU) or `Shaders/EpicDerived/` (GPU), renamed, engine types removed. **ADAPT** = ported but restructured. **OWN** = our code. **SKIP** = not used. `R/` = `Engine/Source/Runtime/Renderer/Private/VT/`, `E/` = `Engine/Source/Runtime/Engine/`, `S/` = `Engine/Shaders/`.

### 2.1 CPU (`native/systems/vt/epic/`)

| UE 5.9 source | Decision | Into | Notes |
|---|---|---|---|
| `R/TexturePagePool.{h,cpp}` | **PORT** | `native/epic/pagepool/src/pagepool.c` | LRU binary heap keyed `(frame << 4) + level` (finer levels go first among equal frames), slot 0 reserved, locked slots leave the heap, never evict a page used in the last `page_free_threshold` frames, hash by (texture, address, level), evict maps the nearest resident ancestor, invalidate a region |
| `R/TexturePageMap.{h,cpp}` | **ADAPT** | `vt_page_map.c` | Virtual page → slot per texture, nearest-ancestor search, page-table update expansion with the painter's order (`ExpandPageTableUpdatePainters`), full refresh |
| `R/VirtualTextureSystem.cpp` (`GatherRequestsTask`, `SubmitRequests`, `FlushCache`, locked tiles, continuous updates) | **ADAPT** | `vt_requests.c` | One thread, one producer per texture. Keeps: resident pages refresh LRU, map the nearest resident ancestor, prefetch up to two levels finer than what is resident, skip until root pages are mapped, free-page test before allocation, upload and production budgets |
| `R/UniquePageList.h`, `UniqueRequestList.h` | **ADAPT** | `vt_requests.c` | Dedup with counts; priority = locked, then producer priority, then invalidate priority, then `count × (1 + level)` |
| `R/VirtualTextureShared.h` | **PORT** (parts) | `vt_requests.c`, header | Priority keys, tile location and update record layout |
| `R/VirtualTexturePhysicalSpace.cpp` (`UpdateResidencyTracking`, pool description) | **PORT** (that function) | `vt_residency.c` | Mip bias: raise above 0.95 visible residency, lower below 0.95, rate 0.2, max 4, off when locked pages exceed 0.65 |
| `E/Private/VT/VirtualTextureScalability.cpp` | **ADAPT** | `vt_defaults.c` | Defaults only (table in §4) |
| `E/Private/VT/RuntimeVirtualTexture.cpp` (`GetProducerDescription`, layer counts, formats, sRGB, `Initialize`) | **PORT** | `vt_rvt.c` | Tile count from the volume's aspect ratio, max level, layer count and format per material type, world-to-UV and height unpack constants |
| `R/RuntimeVirtualTextureRender.cpp` (page UV range with border, ortho view) and `RuntimeVirtualTextureProducer.cpp` | **ADAPT** | `vt_rvt.c` | Per page: UV rectangle grown by `border / tile_size`, camera on the volume's top face looking down. Emitted as a command; no matrices cross the ABI |
| `E/Private/Components/RuntimeVirtualTextureComponent.cpp` (bounds, align to actor, texel snapping, invalidate, preload) | **ADAPT** | Unity (D) | Editor behaviour; invalidate and preload are API calls. Align-to-actor and texel snapping are not written yet |
| `R/VirtualTextureFeedback*.{h,cpp}` | **OWN** | Unity (D) | GPU readback is the engine's job (`AsyncGPUReadback`). UE keeps a ring of pending transfers and drops when it is full; the Unity pass likewise keeps at most 3 in flight |
| `R/TexturePageLocks.*`, `VirtualTextureProducer.*`, `VirtualTextureSpace.*` (texture objects), `AllocatedVirtualTexture.*` | **ADAPT** (rules only) | `vt_requests.c`, `src/` | Max level `min(ceil_log2(max(w,h)) − remove_low_mips, ceil_log2(min(w,h)))`; root pages locked at that level |
| `R/AdaptiveVirtualTexture.*`, `VirtualTextureAllocator.*`, `MeshPaint*`, `*SceneExtension*`, `*SceneProxy*` | **SKIP** | — | §1 |

### 2.2 GPU (`Packages/com.twest.ages.vt/Shaders/EpicDerived/`)

| UE 5.9 source | Decision | Into | Notes |
|---|---|---|---|
| `S/Private/VirtualTextureCommon.ush` | **ADAPT** | `AgesVtCommon.hlsl`, `AgesVtSample.hlsl`, `AgesVtFeedback.hlsl`, unpack in `AgesVtWritePack.hlsl` | `MipLevelAniso2D`, page-table load, feedback word, physical UV, address modes, normal / height / base-colour unpack. Adaptive, 16-bit table, two-table and material-system permutations removed |
| `S/Shared/VirtualTextureDefinitions.h` | **PORT** | same | Feedback level bias 3 |
| `S/Private/PageTableUpdate.usf` | **PORT** | `AgesVtPageTableUpdate.hlsl` | 32-bit path only |
| `S/Private/VirtualTextureMaterial.{usf,ush}` | **ADAPT** | `AgesVtWritePack.hlsl` | Only the per-type MRT packing and the height packing |
| `S/Private/VirtualTextureCompress.usf`, `BCCompressionCommon.ush` | **ADAPT** | `AgesVtCompress.compute.hlsl`, `AgesVtBlockCompress.hlsl` | BC paths only (no ETC, ASTC). `BlockCompressionCommon.ush` and `GammaCorrectionCommon.ush`: fetch and port the used functions. Check each file for third-party notices first (§13) |
| `S/Public/IndirectVirtualTexture*.ush`, `VirtualTextureAdapter.usf`, `VisualizeVirtualTexture.usf`, `Lumen/*` | **SKIP** | — | — |

### 2.3 Engine side (our code)

Components, assets, renderer feature, feedback readback, shader passes, editor tools, sample.

---

## 3. Folders

```
native/systems/vt/
  CMakeLists.txt                        A
  include/ages/ages_vt.h                ours (public contract)
  epic/internal/ages/epic/ages_vt_epic.h   ours (derived contract)
  epic/vt_page_pool.c  vt_page_map.c    A
  epic/vt_requests.c  vt_residency.c    A
  epic/vt_rvt.c  vt_defaults.c          A
  src/vt_internal.h  vt_plugin.cpp  vt_api.c  vt_frame.c   A
  src/vt_state.c                        C
  tests/                                C   (A adds unit tests next to what it writes, in tests/a_*.c)
native/hosts/cli/scenarios_vt.c         C
native/tests/headers/check_vt_headers.sh   C
Packages/com.twest.ages.vt/
  Shaders/EpicDerived/                  B   ported HLSL only
  ShaderLibrary/                        B   our bindings, generated constants
  scripts: scripts/gen_vt_hlsl.py, scripts/check_vt_shaders.sh   B
  Runtime/  Editor/  Shaders/Unity/  Samples~/  Documentation~/   D
```

---

## 4. Data model

**Handles:** `ages_vt` (a world's VT context), `ages_vt_pool` (one physical atlas), `ages_vt_texture` (one virtual texture over a volume).

**Pool** (`ages_vt_pool_desc`): page size and border in texels, layer formats (≤ 3), pool width in pages. Textures with the same format and size share a pool. The engine allocates one atlas per layer, `width_in_pages × (tile_size + 2·border)` texels square, with no mips.

**Virtual texture** (`ages_vt_texture_desc`): pool, material type, width and height in pages (powers of two, ≤ 4096; chosen from the volume's aspect ratio by `describe_rvt`), pages to cut from the low mips, producer priority, flags (continuous update, clear before render).

**Volume** (`ages_vt_volume`): the corner at UV (0,0) and the bottom of the height range as `double[3]`, three unit axes (`axis_u`, `axis_v`, `axis_up`) and three sizes, all in host units. This replaces UE's volume transform. No UE axis convention reaches the ABI.

**Material types** (values as UE's `ERuntimeVirtualTextureMaterialType`):

| Value | Type | Layers (compressed / uncompressed) |
|---|---|---|
| 0 | BaseColor | BC1 / BGRA8 (sRGB) |
| 1 | Mask4 | BC3 / BGRA8 |
| 2 | BaseColor_Normal_Roughness | BC1 + BC3 / 2 × BGRA8 |
| 3 | BaseColor_Normal_Specular | BC3 + BC3 / 2 × BGRA8 |
| 4, 5 | YCoCg layouts | reserved (later) |
| 6 | WorldHeight | R16 |
| 7 | Displacement | BC4 / R16 |

**Defaults** (`default_quality`, UE 5.9 code defaults): uploads per frame 2 (editor 32), pages produced per frame 32 (editor 500), continuous updates 1 (editor 8), page free threshold 15 frames, max anisotropy 8, residency bounds 0.95 / 0.95, locked bound 0.65, rate 0.2, max bias 4. Residency mip bias is on by default (our choice: UE's per-pool switch defaults off and projects set it in configuration). A new project should raise uploads per frame (8 is a reasonable "high" preset): UE games set it through scalability files that we don't read.

**Limits:** 16 textures, 8 pools, 3 layers, 4096 pages a side, 13 mip levels, pool 256 × 256 pages.

---

## 5. C ABI

Full text in `ages_vt.h`. Table `ages_vt_api`:

| Group | Functions | Marking |
|---|---|---|
| Defaults | `default_quality`, `describe_rvt`, `default_pool_desc` | ANY (pure) |
| Context | `create`, `destroy`, `set_quality`, `get_quality` | MAIN (`get_quality` READ) |
| Pools | `pool_create`, `pool_destroy` / `pool_info` | MAIN / READ |
| Textures | `texture_create`, `texture_destroy`, `texture_set_volume` / `texture_info` | MAIN / READ |
| Requests | `submit_feedback`, `request_region`, `invalidate`, `flush` | MAIN |
| Frame | `update`, `pages_discard` | MAIN |
| Debug | `debug_pool_pages` | READ |

### 5.1 Frame contract

Once per rendered frame, before any sampling:

1. `submit_feedback(words, count)` for every readback that has arrived (zero or more). Words are `0xFFFFFFFF` (empty) or: bits 0–11 page x at the requested level, 12–23 page y, 24–27 level + 3, 28–31 table id.
2. `update(frame_input, out)`. The input holds the frame number, the render origin (`double[3]`, for camera-relative constants) and flags (`PRODUCER_NOT_READY`, `EDITOR_BUDGETS`, `UNTHROTTLED`). The output arrays are the host's:
   - `produce[]`: pages to render now, highest priority first.
   - `updates[]` + `ranges[]`: page-table writes, grouped by texture and mip, painter's order inside a group.
   - `constants[]`: one 128-byte block per live texture.
   - counts and statistics (requested, resident, produced, throttled, failed for lack of space), and `FRAME_MORE_PENDING` if an output array was too small (nothing is lost; the rest comes next frame).
3. The engine renders every `produce` page, writes the page tables, then draws the scene.

If the engine cannot render some pages it calls `pages_discard` with their ids before sampling; they are unmapped, their ancestors are shown instead, and the page-table writes for that come out of the next `update`.

### 5.2 Page-table update record

8 bytes, the layout UE's shader reads: `uint32 vaddress` (Morton, mip 0 units), `uint16 ptile` (x | y << 8), `uint8 vlevel`, `uint8 vlog_size`. A page-table texel is `vlevel | px << 4 | py << 12`; 0 is unmapped.

### 5.3 Validation and versioning

Handles carry generations. Structs start with `size` and `version`. NaN and Inf are rejected; ranges are clamped as UE clamps them. Feedback words are untrusted GPU data: unknown table ids, levels and addresses outside the texture are ignored and counted. `AGES_VT_API_MAJOR 1`, `MINOR 0`, state schema 1.

---

## 6. Threading

All CPU work is MAIN: one `submit_feedback` and one `update` per frame. Feedback at 1/16 resolution of 1440p is about 14,000 words, which dedup to a few thousand pages. No threads, no RANGE, no ABI addition. If a profile ever shows `submit_feedback` as hot, a RANGE decode can be added in a minor version.

---

## 7. Hot-swap state

The atlases and page tables are engine textures and survive a swap, so the library must keep residency or the textures would no longer match.

| Chunk | Flags | Contents |
|---|---|---|
| `VTCX` | required | Per context: quality, frame number, update serial, handle pools |
| `VTPO` | required | Per pool: description, residency bias, every used slot (owner texture, address, level, last-used frame, flags) |
| `VTTX` | required | Per texture: description with volume, root mapped, table written, continuous cursor, creation frame |

Fields are written one by one, little-endian. `state_load` rebuilds the heap, hashes and page maps, and flags every page table for a full refresh, so the first `update` rewrites identical tables: **no pop**. Feedback not yet processed is not saved (it is asked for again), and `pages_discard` of pages from before the swap returns `AGES_ERR_INVALID_HANDLE`.

---

## 8. Axes and units

UE assumes Z-up. Here the volume carries its own axes (§4), so the library uses no world axis at all except what `describe_rvt` takes from the caller. Page coordinates are 2D in (u, v). Height is `dot(position − origin, axis_up) / size_up`. Units are the host's; nothing is converted. A ctest runs the same scene with Z-up centimetres, Y-up metres and Y-up right-handed and expects identical page requests and updates.

---

## 9. Unity binding (`com.twest.ages.vt`)

**Authoring**
- `AgesVirtualTexture` (ScriptableObject, `Create > AGES > Virtual Texturing`): material type, size in pages, page size, border, compression, low mips removed, priority, continuous update.
- `AgesVirtualTextureVolume` (component): the box. Fields: asset, writer layer mask. "Fit to terrain or selection" button. Gizmo shows bounds and the UV origin.
- `AgesVirtualTextureWriter` (component): marks a renderer or terrain as written into a volume; adding, moving or removing it invalidates its bounds.
- `AgesVirtualTextureQuality` (ScriptableObject): the quality block and pool sizes.

**Runtime**
- `AgesVtWorld`: owns the `ages_vt` context, one pool per format and size, the atlas and page-table textures, feedback readbacks.
- `AgesVtRendererFeature` (URP 17 RenderGraph), per camera:
  1. feedback pass: draw renderers that have the `AgesVtFeedback` pass into a 1/N `R32_UInt` target with a per-frame jitter; `AsyncGPUReadback` → `submit_feedback` next frame;
  2. once per frame: `update`;
  3. page render: for each `produce` command, draw the writers that overlap with an ortho matrix built from the command into temporary MRTs (batches of 8), pass `AgesVtWrite`;
  4. compress or copy into the atlas slot (`CopyTexture` from a `R32G32B32A32_UInt` or `R32G32_UInt` block target; uncompressed if the platform cannot);
  5. page-table draws per (texture, mip) from a structured buffer;
  6. set globals; the scene renders as usual.

**Shaders** (`Shaders/Unity/`, ours): a lit sample shader that reads the VT, a terrain writer, a mesh writer (also used for decals and roads), and includes plus Shader Graph custom functions `AgesVtSample`, `AgesVtWriteOutput`.

**Hot swap:** the binding core drives it; textures and readbacks stay, `update` rewrites the page tables.

---

## 10. Editor (`docs/EDITOR-UX.md`)

Details in `EDITOR.md`. In short: inspectors derived from `AgesInspector` with inline validation and fixes; a Scene overlay and gizmos for volumes; `Window/AGES/Virtual Texturing/Virtual Texture Debugger` (`AgesWindow`): pool atlas with a residency overlay, page table per mip, produce and fault plots, mip bias, hot-swap status; a mip-colour view mode; `Tools/AGES/Virtual Texturing/Validate All` and `Rebuild Pages`.

---

## 11. Dependencies

On `main` today: `ages_abi.h`, `ages_plugin.h`, the loader, `ages_core`, `ages_host_cli`, `scripts/gen_bindings.py`, `com.twest.ages`, `com.twest.ages.editor`, URP 17.7. No other system is required. The shared page pool (`native/epic/pagepool`) is linked in, not a plugin. Optional later: VSM and virtual geometry as page writers; world streaming calling `invalidate` when a cell loads.

---

## 12. Tests and validator

**Native** (ctest `ages_vt_*`):

| Test | Checks |
|---|---|
| `pool_lru` (A) | LRU order, same-frame protection, finer levels evicted first, locked pages stay, slot 0 never used |
| `pagepool_shared` (A) | Three domains in one pool do not collide; per-domain minimum (never evicted below it) and cap (replaces its own oldest page); locked pages and restore keep the domain counts; the frame planner loads best-first within a budget, protects resident and recent pages, and loads a page listed twice once |
| `page_table` (A) | Replays updates into a CPU mip chain and compares every texel with a brute-force "nearest resident ancestor" answer, over random map and unmap sequences |
| `feedback` | Word decode, dedup counts, bad words ignored |
| `priority_budget` | Locked first, then priorities; budgets; nothing lost when throttled |
| `invalidate` | Region to pages at all levels, recently used pages re-produced in place, old ones evicted |
| `residency` | Bias rises, falls, clamps, switches off with many locked pages |
| `rvt_describe` | Aspect ratio to page counts, max level, formats, page UV rectangle with border |
| `space_invariance` | §8 |
| `state_roundtrip`, `fuzz_state` | Byte-identical save/load/save; 10k mutated blobs; ASan/UBSan with clang |
| `validation` | NaN, bad handles, short structs, small output arrays |
| CLI | `ages_host_cli swaptest vt v1 v1 --frames 2000 --every 50`, scenario `vt`: a camera path over two textures, synthetic feedback, invalidations; golden observation hash |

**Shaders:** `scripts/check_vt_shaders.sh` (pinned DXC), `scripts/gen_vt_hlsl.py --check`.

**Unity batch validator** `AgesVtValidators.Run` (prints `AGES-PASS` / `AGES-FAIL`):
- `vt.bindings`: generated struct sizes equal the native dump;
- `vt.pagetable`: GPU page tables read back equal the CPU mirror;
- `vt.content`: a patterned ground sampled through the VT matches the direct render within a stated tolerance, per material type;
- `vt.compression`: BC atlas versus uncompressed within tolerance;
- `vt.invalidate`: move a writer, the next frames show the new position;
- `vt.pool_pressure`: a small pool never shows an unmapped (black) texel;
- `vt.hotswap`: swap, max pixel delta below 1/255;
- `editor.audit`, `editor.windows`, `editor.undo` (EDITOR-UX §12).

---

## 13. Licence, names, sources, third party

- Derived code only in `native/systems/vt/epic/` and `Packages/com.twest.ages.vt/Shaders/EpicDerived/`, with the ARCHITECTURE §1a header and Epic's two notice lines. Our files are MIT. The package ships `LICENSE-UnrealEngine-EULA.md`, the fork notice, and the build gate like the other packages.
- Names: `AgesVt*`, `AgesVirtualTexture*`, `Ages.Vt`, `ages_vt_*`. No Epic product names.
- Sources fetched into the local UE 5.9.0 source tree: every file under `Engine/Source/Runtime/{Renderer,Engine,RenderCore}` and `Engine/Shaders` at the tag whose path contains `VirtualTextur`, `/VT/`, or `PageFeedback` (124 files), plus `S/Private/PageTableUpdate.usf` and `BCCompressionCommon.ush`.
- **How far the port map is verified.** Read in part (the sections that carry the algorithm): `VirtualTextureSystem.{h,cpp}`, `TexturePagePool.{h,cpp}`, `TexturePageMap.{h,cpp}`, `VirtualTextureSpace.{h,cpp}`, `VirtualTexturePhysicalSpace.{h,cpp}`, `VirtualTextureAllocator.h`, `VirtualTextureShared.h`, `UniqueRequestList.h`, `RuntimeVirtualTexture.{h,cpp}`, `RuntimeVirtualTextureProducer.cpp`, `RuntimeVirtualTextureRender.{h,cpp}`, `VirtualTextureScalability.cpp`, `VirtualTextureCommon.ush`, `PageTableUpdate.usf`, `VirtualTextureMaterial.usf`, `VirtualTextureCompress.usf`. **Skimmed** (declarations and function lists only): the feedback readback files, `VirtualTextureProducer.h`, `TexturePageLocks.h`, `RuntimeVirtualTextureComponent.cpp`, and of `AllocatedVirtualTexture.cpp` the max-level and page-table uniform lines. **Unread:** everything marked SKIP. A track reads a file before porting from it.
- The whole 5.9.0 `Engine/Source`, `Engine/Plugins` and `Engine/Shaders` trees are available locally: nothing needs fetching. `GammaCorrectionCommon.ush` (sRGB curves) was read and ported in part; `BlockCompressionCommon.ush` has not been read.
- Third party: no `.tps` file was found among those files, and none was seen for the two shader files. SCOPE-ALL row 24 lists none. **It still has to check** `BCCompressionCommon.ush`, `BlockCompressionCommon.ush` and their folder for notices before porting compression; if a notice names code we can't take, write our own BC encoder.
- No MPL, GPL or LGPL code.
- Patents: SCOPE-ALL flags none for this row. Virtual texturing is old technique, but the general EULA note (§2.1 there) applies.

---

## 14. Risks and open points

1. **URP feedback pre-pass cost.** Surfaces that sample a VT are drawn twice (once at low resolution). Measure in D; the UAV path is the fallback.
2. **Compressed `CopyTexture`** from UInt block targets must be checked on Vulkan and D3D12 in Unity 6000.7. Uncompressed works everywhere.
3. **Custom shaders.** Only materials that include our functions can write or sample. Unity Terrain needs our terrain writer shader.
4. **Page rendering of arbitrary renderers** uses `CommandBuffer.DrawRenderer` per writer per page. Cull writers by bounds against the page; batch pages.
5. **`pagepool` is a static shared library, not a plugin** (decision 2): it has no ABI table of its own, so it is not hot-swapped. Engine bindings for the geometry streaming and shadow map domains arrive with those systems.
6. **16 textures** is a hard limit of the feedback word.
