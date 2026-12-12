# Terrain: design (ages_terrain)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **terrain**. It is a runtime heightfield terrain in the style of UE 5.9's landscape: continuous LOD, painted material layers, holes, collision data, runtime edits, procedural grass and foliage. Package `com.twest.ages.terrain`, C prefix `ages_terrain_`, C# namespace `Ages.Terrain`.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree.

| Contract file | Who | What |
|---|---|---|
| `native/systems/terrain/include/ages/ages_terrain.h` | public ABI (ours, MIT) | function table, structs, GPU data layout |
| `native/systems/terrain/epic/internal/ages/epic/ages_terrain_epic.h` | internal, derived (EULA only) | ported CPU algorithms: LOD, packing, mips, grass, foliage simulation |
| `native/systems/terrain/src/terrain_internal.hpp` | internal (ours, MIT) | the instance data shared by both halves |
| `native/tests/headers/{terrain_headers_check.c,check_terrain_headers.sh}` | ours | compile check (**not yet run**) |

## 0. Decisions

1. **One heightfield per terrain object.** A terrain is a global grid of `uint16` heights split into components, as UE splits a landscape. A world larger than the 16384-texel atlas limit uses several terrain objects.
2. **UE's encoding, our units.** Height = `(h − 32768) × height_step` host units. UE stores `(h − 32768)/128` and scales by the actor's Z scale; `height_step` is that product. The default 1/64 m gives ±512 m.
3. **Axes from `ages_space`.** Grid column x runs along `space.right`, grid row y along `space.forward`, height along `space.up`. That is exactly the `ages_phys` heightfield layout, so a host can cook physics from our collision output without reshuffling. UE grid X is our x and UE grid Y our y. The terrain has an origin but no rotation or scale.
4. **CPU in native, drawing in the engine.** The library selects LODs, culls, builds draw lists, writes the GPU texel data, and builds grass and foliage instances. The engine owns every texture, buffer and draw call.
5. **Hot paths are RANGE.** LOD, texel writing, collision, queries, grass building and foliage culling are job-safe range calls.
6. **Our own splat shader.** UE's landscape look comes from its material graph, which is not ported. Only the three layer-blend rules (weight, alpha, height) are ported.
7. **PhysX through MeshColliders** in Unity. Unity's `TerrainData` needs 2^n+1 resolutions that do not match component sizes.
8. **Editing is runtime code of our own.** UE's sculpt and paint tools are editor modules; our brushes live in the library (MIT) and work in the editor and in players.

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Asset and instance, packing and normals, mips, continuous LOD with morphing, culling and draw list, queries and raycast, collision export, holes, URP surface shader with layers, MeshColliders, hot-swap |
| M2 | Runtime sculpt/paint/hole brushes, state save/load of edits, editor brush tool, Unity `TerrainData` importer |
| M3 | Grass: varieties, cell cache, placement, instanced drawing |
| M4 | Procedural foliage simulation, placement filters, foliage instance sets, culling and drawing, paint-foliage brush |
| M5 | Samples and performance pass; host wiring to `pcg`, `phys`, `stream`; LOD seams between neighbouring terrain objects |

## 2. Port map

**PORT** = algorithm ported into `epic/` (CPU) or `Shaders/EpicDerived/` (GPU). **ADAPT** = ported but restructured. **OWN** = our code. **SKIP** = not used. Paths are relative to `Engine/Source/Runtime/` unless they start with `Shaders/` (relative to `Engine/`).

### 2.1 Ported

| UE 5.9 source | Decision | What is taken |
|---|---|---|
| `Landscape/Public/LandscapeDataAccess.h` | PORT | height and normal packing, constants |
| `Landscape/Private/LandscapeEdit.cpp` (`GenerateHeightmapMips`, `GenerateWeightmapMips`, `UpdateCollisionHeightData`, `UpdateDominantLayerBuffer`) | PORT | mip chain (mip vertices are resampled, not subsampled), normal calculation as used there, collision samples, dominant layer per cell, visibility threshold 2/3. These four functions only; the rest of the file is editor code |
| `Landscape/Private/LandscapeRender.cpp` (LOD screen ratios in the section proxy constructor, `ComputeLODForView`, `ComputeLODFromScreenSize`, `ComputeLODBias`, shared index-buffer triangulation) | PORT | continuous LOD per component; quad diagonal. Defaults `LOD0ScreenSize 0.5`, `LOD0Distribution 1.25`, `LODDistribution 3.0`, `LODBlendRange 0.1` (`Classes/LandscapeProxy.h`) |
| `Engine/Private/SceneManagement.cpp` (`ComputeBoundsScreenRadiusSquared`) | PORT | screen-size metric (perspective views) |
| `Landscape/Private/LandscapeCollision.cpp` (`GenerateCollisionData`, height query helpers) | ADAPT | sample layout, hole cells, material per cell. No Chaos types |
| `Landscape/Private/LandscapeLayerInfoObject.cpp`, `Classes/LandscapeLayerInfoObject.h` | ADAPT | per-layer settings and defaults only |
| `Shaders/Private/LandscapeVertexFactory.ush` (`GetSectionLod`, `GetNeighborSectionLodFromOffset`, `CalcLOD`, the morph in `GetVertexFactoryIntermediates`) | PORT | vertex LOD blend and morph |
| `Landscape/Private/Materials/MaterialExpressionLandscapeLayerBlend.cpp` | ADAPT | the weight / alpha / height blend arithmetic only, as HLSL |
| `Landscape/Private/LandscapeGrass.cpp` (`FGrassVariety` defaults, `FGrassBuilderBase`, `FAsyncGrassBuilder::Build`, `SampleLandscapeAtLocationLocal`, `GetRandomScale`, the cell/subsection layout and max-instance rules in `UpdateGrass`) | ADAPT | deterministic placement: jittered grid or Halton, weight acceptance, scale modes, yaw, normal alignment, exclusion boxes, cull distances |
| `Landscape/Classes/LandscapeGrassType.h` | ADAPT | variety fields and clamps |
| `Core/Public/Math/RandomStream.h` | PORT | the random stream grass and foliage use (placement parity) |
| `Foliage/Private/ProceduralFoliage{Tile,Instance,Broadphase,Spawner,Component}.cpp` | ADAPT | ecological simulation (seeding, spread, ageing, shade and collision domination), unique tiles, tile hashing, overlap composition |
| `Foliage/Public/FoliageType.h`, `Foliage/Private/InstancedFoliage.cpp` (`FoliageTypeObject` defaults, placement filter checks only) | ADAPT | density, radius, scale, Z offset, align, random pitch/yaw, slope and height intervals, layer weight rules, density falloff |

### 2.2 Own code (MIT)

Plugin, handles, state, asset store; frustum culling and draw lists; queries and heightfield raycast; runtime edit brushes; grass cell cache; foliage instance sets, cell grid and culling; Halton sampling; the splat shader; all Unity code. UE's equivalents are bound to UObject, the renderer scene or the editor.

### 2.3 Left out, and why

| Left out | Why |
|---|---|
| Landscape editor modules, `LandscapeEdit*` apart from the four functions above, edit layers, blueprint brushes, gizmos, HLOD builder | editor-only; our tools are our own |
| Material expressions and the material graph | UE's material compiler is not ported |
| Landscape splines and spline meshes | editor-time deformation; a Unity spline tool can call our brushes (later) |
| UE virtual geometry landscape | belongs to virtual geometry, which takes no ported code; a user can export meshes |
| Runtime virtual texturing | row 24 `vt`, not built |
| Texture streaming (`LandscapeTextureStreaming*`, storage provider), async readback, edge fixup | UE streaming and render-target machinery |
| GPU landscape culling, ray tracing, mobile renderer, GPU grass-weight pass (`LandscapeGrassWeight.usf`) | grass weights come from painted layers on the CPU |
| Physical material render pass | collision uses the dominant layer |
| `InstancedFoliage.cpp` storage and painting, ISM components, interactive foliage, grass ISM component | UObject actor storage; engines have instancing |
| `HierarchicalInstancedStaticMesh` cluster tree | our cell grid culls grass and foliage; revisit after M4 measurements |
| Wind (`DynamicWind`), SpeedTree | row 21 `wind`; **SpeedTree wind is never ported** |
| Water | row 20 `water` |

## 3. Folders and ownership

```
native/systems/terrain/
  CMakeLists.txt                            C
  include/ages/ages_terrain.h               ours
  epic/internal/ages/epic/ages_terrain_epic.h   ours
  epic/terrain_data.cpp terrain_lod.cpp     A
  epic/terrain_grass.cpp terrain_foliage.cpp terrain_random.cpp   B
  src/terrain_internal.hpp                  ours
  src/terrain_plugin.cpp terrain_asset.cpp terrain_view.cpp terrain_collision.cpp
      terrain_query.cpp terrain_edit.cpp terrain_state.cpp        A
  src/terrain_grass.cpp terrain_foliage.cpp B
  tests/                                    C
native/hosts/cli/scenarios_terrain.c        C
Packages/com.twest.ages.terrain/            D
  Runtime/ (Generated/, EpicDerived/ if needed)  Editor/  Tests/Editor/
  Shaders/EpicDerived/   ages_terrain_morph.hlsl, ages_terrain_layer_blend.hlsl
  Shaders/Unity/         our .shader files
Assets/AgesSamples/Terrain/                 D
```

## 4. Data model

**Layout.** `components_x × components_y` components, each of `subsections` × `subsections` (1 or 2) subsections of `subsection_verts` (8, 16, 32, 64, 128 or 256, a power of two) vertices per side. `quads_per_subsection = verts − 1`; `quads_per_component = subsections × that`. The global grid has `components × quads_per_component + 1` samples per axis, row-major, x fastest. Component borders are shared samples.

**GPU atlas.** As UE, the heightmap texture repeats border vertices per subsection, so each mip level halves cleanly: atlas width = `components_x × subsections × subsection_verts >> mip`. The limit is 16384 texels per side. Texel RGBA8 = height high byte, height low byte, normal x, normal y (UE's `PackHeight`/`PackNormal`), where normal x is along `right` and y along `forward`.

**Layers.** Up to 16 painted layers, one `uint8` per sample per layer. Weights on the GPU go into RGBA8 atlases, four layers each, with the same layout as the height atlas.

**Holes.** A per-sample `uint8` visibility plane (0 solid, 255 hole). A cell is removed when its dominant sample passes UE's 2/3 threshold; the shader clips with the same threshold.

**LODs.** LOD count per component = `log2(subsection_verts)`; LOD L draws `(subsection_verts >> L)` vertices per side per subsection.

## 5. ABI

**Handles:** `ages_terrain` (instance), `ages_terrain_view` (camera state: grass cell cache, LOD hysteresis), `ages_terrain_foliage_set` (instance set).

**Assets** are host-owned and re-registered after a swap: `asset_register(id, desc)` copies the base heights, weights and holes. `terrain_create` makes an instance of an asset; the first edit gives the instance its own copy.

**Threading:** each function is marked MAIN, READ or RANGE in the header. The library owns no threads. Only `foliage_simulate` (offline) uses `host->parallel_for`.

**A frame in the engine:**
1. MAIN: apply edits; `grass_update` returns cells to build and drop.
2. RANGE: `lod_range` over components; `texels_range` over dirty components.
3. READ: `build_draw_list` (cull and group by LOD).
4. RANGE: `grass_build_range`; `foliage_cull_range`.
5. The engine uploads and draws.

**Draw list.** One instance per visible subsection: component index, subsection x/y, mesh LOD = `floor(section LOD)`. Instances are grouped by LOD so the engine draws one shared grid mesh per LOD, indirect. The vertex shader needs the fractional LOD of every component (a buffer of `components_x × components_y` floats) to morph and to take the neighbour's LOD at edges.

**Conventions.** Positions are host units in world space (terrain origin applied). Frustum planes are `(n, d)` with `dot(n, p) + d >= 0` inside. No matrices: the view passes `screen_multiple` = `max(P00, P11) / 2`.

**State** (schema 1), chunks: `TRNI` instances (asset id, origin, settings, layers), `TRNE` edited components (heights, weights, holes, stored uncompressed), `TRNG` grass varieties, `TRNF` foliage sets, `TRNV` views. Loading checks that every asset id is registered with matching dimensions. Each view's live grass cell keys are saved; grass instances are not, they rebuild identically.

**Determinism.** Same inputs give bit-identical LODs, texels, grass and foliage (`AGES_CAP_DETERMINISTIC`). Foliage iterates instances in creation order; UE's version iterates a hash set and says so in a comment.

## 6. Collision and queries

`collision_range` writes, per component at collision LOD L: `float` heights (`n × n`, `n = quads_per_component >> L` cells + 1) and `uint8` material per cell (dominant layer index, or 255 for a hole). Rows run along `forward`, columns along `right`, matching `ages_phys_heightfield_cook_desc`. `sample_range` returns height, normal, dominant layer and hole flag at world points; `raycast_range` walks the grid cell by cell (our code). Quads split on the diagonal from (0,0) to (1,1); We check this against UE's shared index buffer, and We check it against the `ages_phys` heightfield.

## 7. Grass

A **variety** names a host mesh id, a layer (its weight is the density mask), density per 100 m², cull distances, scale rules and flags. `density_scale` arrives with each view update but applies to the whole terrain and is capped at 1 (`grass_build_range` takes no view). A **grass cell** is one (component, variety, sub-cell). `grass_update` keeps the per-view set of live cells inside the end cull distance, with hysteresis and a per-call build budget. `grass_build_range` fills `ages_transform` arrays, `max_per_cell` apart. UE takes weights from a material output; we take them from the painted layer, bilinearly, as `SampleLandscapeAtLocationLocal` does.

## 8. Foliage

1. `foliage_simulate` runs the ecological simulation over `num_unique_tiles` square tiles and returns 2D seeds (position in the tile, type, age, scale, rotation).
2. `foliage_place` tiles those seeds over a region, composes overlaps as UE does, snaps each to the terrain and applies the filters (slope, height, layer weight, falloff).
3. The result goes into a **foliage set** (`foliage_add`), which owns a cell grid; instances can also be added or removed by hand (paint tool).
4. `foliage_cull_range` writes visible instance indices per cell for a view.

## 9. Runtime edits

`edit_apply` takes a brush (raise, lower, smooth, flatten, set height, noise, paint layer, erase layer, hole, fill) with centre, radius, falloff and strength; it returns the dirty sample rectangle and component range. Painting renormalises the other weight layers so a sample sums to 255. `region_read`/`region_write` move raw rectangles (undo, importers, netcode).

## 10. Unity binding (`com.twest.ages.terrain`)

- `AgesTerrainAsset` (ScriptableObject): layout, `height_step`, spacing, base heights, weights and holes as sub-assets; layer references.
- `AgesTerrainLayer`: albedo, normal, mask (height in B), tiling, blend type, `PhysicsMaterial`.
- `AgesGrassType`: list of varieties. `AgesFoliageType`, `AgesFoliageSpawner`.
- Components: `AgesTerrainComponent` (instance, renderer, textures, jobs; the name `AgesTerrain` is taken by the generated constants class), `AgesTerrainCollider` (one MeshCollider per component, `Physics.BakeMesh` in jobs), `AgesGrassRenderer`, `AgesFoliageVolume`.
- Drawing: `Graphics.RenderPrimitivesIndexedIndirect` per LOD with `Shaders/Unity/AgesTerrain.shader` (URP Lit; ForwardLit, ShadowCaster, DepthOnly, DepthNormals passes). One draw list per camera; the shadow pass reuses the main camera's LODs, as UE does by default. Grass and foliage use `Graphics.RenderMeshIndirect`.
- Hot-swap: on `OnSwapped`, re-register assets before the state loads, then mark every texture and buffer dirty.
- Importer: build an `AgesTerrainAsset` from a Unity `TerrainData` (heights resampled to the component layout).

## 11. Editor tools

In [`EDITOR.md`](EDITOR.md), following `docs/EDITOR-UX.md`.

## 12. Dependencies (all on main)

| On | Use | Linking |
|---|---|---|
| core, loader, `com.twest.ages`, `com.twest.ages.editor` | everything | required |
| `ages_phys` | heightfield cooked from `collision_range` | host wiring in D; optional |
| `ages_pcg` | terrain as a surface to sample | host feeds points; M5 |
| `ages_stream` | terrain objects as streaming cells | host wiring; M5 |
| `ages_sky` | fog applies to the terrain shader through URP | none |
| `com.twest.ages.shadows` (VSM) | terrain as a shadow caster | M5 |

Systems never link each other. `vt` and `sdf` (rows 24, 22) would help later and are not needed.

## 13. Tests and validator

ctests `ages_terrain_<name>` (We write them from the contract): `layout` (atlas and grid maths), `pack` (heights and normals round trip), `mips` (reference values, borders shared across subsections), `lod` (monotonic with distance, UE reference points), `draw_list` (every visible subsection once), `query_collision` (sample, raycast and collision agree), `holes`, `edit`, `state` (round trip with edits), `fuzz_state`, `grass_determinism`, `foliage_sim` (no two survivors overlap), `threads` (RANGE results independent of the split), `space` (Z-up right-handed vs Y-up left-handed give the same terrain).

CLI scenario `terrain`: create, brush, query and build grass for N frames, hot-swapping, with a state hash compared to an uninterrupted run.

Unity batch validator `Ages.Terrain.Tests.Validate` prints `AGES-PASS`/`AGES-FAIL` for: binding sizes against `layout_dump.c`; asset create and draw in an offscreen camera (non-empty image, no cracks along component borders against a clear colour); collider raycast equals `sample_range`; brush then undo restores bytes; hot-swap keeps the edit; grass count is stable across two runs; `editor.audit`, `editor.windows`, `editor.undo`.

## 14. Legal

- No `.tps` file exists under `Runtime/Landscape` or `Runtime/Foliage`. Any other folder code is taken from is re-checked and record every ported file in `docs/SOURCES.md`.
- Derived code only in `epic/` and `Shaders/EpicDerived/`, with the header in ARCHITECTURE §1a. Our names carry no Epic trademark ("terrain", not "landscape", for public names).
- No third-party library is needed. Halton is written from the radical-inverse definition.

### How far the sources were read

The map above was first written from parts of the files; the screen-radius formula and the foliage simulation, tile hash and composition were checked against the source afterwards. Orthographic views (UE ignores distance there) are not handled. `HierarchicalInstancedStaticMesh.cpp` was not needed.

## 15. Risks

- **Mip parity and cracks.** Resampled mips and the neighbour-LOD rule must match between CPU and shader; the validator's crack test is the check.
- **Atlas upload cost** after brush strokes: upload only dirty components (`Texture2D.SetPixelData` per mip region or a compute copy).
- **State size** for heavily edited large terrains: only edited components are stored.
- **Collision diagonal** matches `ages_phys`'s heightfield in its source; our raycast comparison has still to confirm it.
- **Grass main-thread cost** in `grass_update` with many varieties; the budget bounds it.
- The terrain is far smaller in features than UE's. Without a material graph, layer looks are fixed to our shader (users can copy and edit it).
