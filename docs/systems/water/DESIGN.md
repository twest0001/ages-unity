# Water and buoyancy (`water`): design

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

*Source: Unreal Engine tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`.*

Library `ages_water`, package `com.twest.ages.water`, C prefix `ages_water_`, C# namespace `Ages.Water`. Unity's HDRP has a water system; URP, the target here, has none.

## 1. What it does

1. **Water bodies:** oceans, lakes and rivers described by splines, with islands and exclusion boxes.
2. **Waves:** sums of Gerstner waves, generated from a few parameters or listed by hand, dampened near shores.
3. **Queries:** for any batch of points: is it in water, surface height and normal, depth, immersion, flow velocity.
4. **Buoyancy:** forces on floating objects, either from spherical pontoons (boats, vehicles) or from box and hull shapes clipped by the water surface (debris, props).
5. **Surface mesh selection:** which water tiles to draw for a camera, at which level of detail.
6. **Rendering in URP:** wave displacement and single-layer water shading, plus an underwater pass.

The native library is the CPU half. It owns no GPU resource and never moves a rigid body: it returns forces and the host applies them.

## 2. What is ported

Paths are under `Engine/` in the source tree. Native ports go in `native/systems/water/epic/`, shader ports in `Packages/com.twest.ages.water/Shaders/EpicDerived/`, each with the derived-file header (ARCHITECTURE §1a) and Epic's notices.

`W` = `Plugins/Experimental/Water/Source/Runtime`, `B` = `Plugins/Experimental/Buoyancy/Source/Runtime`.

| Piece | Source files | What we take |
|---|---|---|
| Wave set generation | `W/Private/GerstnerWaterWaves.cpp`, `W/Public/GerstnerWaterWaves.h`, `Source/Runtime/Core/Public/Math/RandomStream.h` | `UGerstnerWaterWaveGeneratorSimple` (same seed gives the same waves), `FGerstnerWave::Recompute`, maximum wave height |
| Wave evaluation | `W/Private/GerstnerWaveEvaluation.cpp` | height with the two-sample steepness correction, simple (cosine only) height, normal, depth attenuation |
| Water queries | `W/Private/WaterBodyComponent.cpp` (`QueryWaterInfoClosestToWorldLocation`, `GetWaveInfoAtPosition`), `W/Private/WaterBodyTypes.cpp` (`FSolverSafeWaterBodyData`), `W/Public/WaterBodyTypes.h` | the rules for plane height, plane normal, depth (terrain, ocean fallback, lake spline depth, river spline depth), waves on lakes and oceans only, immersion, velocity, exclusion |
| Pontoon buoyancy | `W/Private/BuoyancyComponent.cpp`, `W/Public/BuoyancyTypes.h` | submerged sphere-cap volume, vertical damping, speed ramp, force limit, linear and angular drag, river current and shore push, choice of body by greatest immersion |
| Shape buoyancy | `B/Private/BuoyancyAlgorithms.cpp`, `B/Public/BuoyancyAlgorithms.h`, the force section of `B/Private/BuoyancySubsystem.cpp` | clipping a box or convex hull by the water plane, bounds subdivision, Archimedes force at the submerged centre, per-triangle drag and lift, semi-implicit drag limit |
| Tile selection | `W/Private/WaterQuadTree.cpp`, `W/Public/WaterQuadTree.h` | quadtree over water bodies, level-of-detail selection, height morph, far-distance skirt |
| Wave and morph shader | `Plugins/Experimental/Water/Shaders/Private/GerstnerWaveFunctions.ush`, `WaterMeshVertexFactory.ush` | vertex displacement and normals, level-of-detail morphing |
| Water shading | `Shaders/Private/SingleLayerWaterShading.ush`, `SingleLayerWaterCommon.ush`, the composite math in `SingleLayerWaterComposite.usf` | scattering, absorption, phase function, Fresnel, refraction of the scene behind |

No `.tps` third-party notice exists under the Water or Buoyancy plugins. The mass split between pontoons uses `FSimpleSuspensionHelpers::ComputeSprungMasses` upstream; we **write our own** minimum-norm solve (weights sum to 1, weighted horizontal position equals the centre of mass) instead of porting it.

## 3. What is left out, and why

| Left out | Why |
|---|---|
| Landscape editing brushes (`Source/Editor/*Brush*`, `JumpFloodComponent2D`) | Editor code bound to UE's landscape. Milestone 2 offers our own Unity Terrain carve tool. |
| `WaterAdvanced` (shallow-water simulation, FFT ocean patches), `BakedShallowWaterSimulationComponent` | GPU simulations authored as UE particle systems; they wait for the VFX runtime (SCOPE-ALL row 31). |
| `DataInterfaceWater`, `WaterFunctionLibrary` | Same. |
| GPU quadtree (`WaterQuadTreeGPU.cpp`, `WaterQuadTree*.usf`) | CPU selection is enough and portable. |
| Water info texture rendering (`WaterInfoRendering.cpp`, `WaterViewExtension.cpp`) | Bound to UE's renderer. Replaced by our own CPU bake (`info_bake_range`), uploaded as a float texture by `AgesWaterSurface`. |
| Collision components for lakes and oceans, HLOD, static-mesh and custom ("transition") water bodies, navigation, audio intensity, environment query test | Engine integration; Unity has its own. |
| Physics-thread plumbing (`BuoyancyManager`, async input and output) | Replaced by the ABI's MAIN/RANGE frame pattern. |
| `BuoyancyField` (water drag on cloth) | Belongs to the cloth track. |
| `UGerstnerWaterWaveGeneratorSpectrum` | Not implemented upstream (a `todo`). |
| Mobile single-layer water path | One shader path, with a low-end quality level. |

## 4. Differences from the source (intentional)

- **Units.** The ABI carries physical parameters in SI with the unit in the field name and positions in host units. UE's centimetre defaults are converted once, in `epic/`: buoyancy coefficient 0.1 → 1000 N/m³; damping 1000 → 1000 N per m/s; second-order damping 1 → 100 N per (m/s)²; force limit 5 000 000 → 50 000 N; gravity 9.8 m/s².
- **Axes.** Wave and spline maths use the plane spanned by `space.forward` (wave X) and `space.right` (wave Y); height is along `space.up`. UE assumes X forward, Y right, Z up.
- **Time.** Wave phase is computed from a `double` time and reduced modulo 2π before the float sine and cosine, so far-from-zero times stay stable.
- **No large-world tile blending** (`BlendWaveBetweenLWCTiles`): hosts pass positions relative to their own origin.
- **Spline.** UE's `FInterpCurve` is replaced by our own cubic Hermite spline (`src/`), tessellated at registration into a polyline with a grid for closest-point lookup. Same inputs (points, arrive and leave tangents), slightly different closest-point results.
- **Landscape depth** becomes host-provided height grids (`terrain_register`).
- **Pontoon centring.** With `AGES_WATER_FLOAT_CENTER_ON_COM` (the default) a pontoon's position is relative to the centre of mass, in the weights and in the world position. Upstream always places pontoons from the component transform, and `bCenterPontoonsOnCOM` changes only the positions fed to the weight calculation. The two agree when the centre of mass is at the body origin.
- **Upstream quirk kept:** the CPU normal ignores the vertical normal term (`GerstnerWaveEvaluation.cpp` writes 0), while the shader uses it. Heights agree; keep both as upstream.

## 5. Architecture

```
Unity components ─► Ages.Water (C#) ─► ages_loader ─► libages_water
  Rigidbody / AgesBody  ◄── forces ──┘                  src/   our code: registry, splines, grids, state, orchestration
  URP renderer feature  ◄── tiles, wave data            epic/  ported rules: waves, queries, buoyancy, tile selection
```

- **Seam between our code and ported code:** `native/systems/water/src/water_core.h` (our own, MIT). `src/` and `epic/` call each other only through the plain structs and functions it declares; `epic/` never reaches into the world's containers.
- **Threads:** MAIN for create, set, register, `step_begin`, `step_end`, state. RANGE for `step_range` (per floater) and `info_bake_range` (per texel). READ for queries and tile selection.
- **Determinism:** CPU results are deterministic (`ages::` maths, fixed iteration order). The GPU copy of the waves matches to float precision, not bit for bit.
- **State** (hot-swap and saves): chunks `WAVE`, `WRLD` (world settings, exclusions, the surface desc), `BODY`, `FLOT`; splines, prepared waves and the tile tree are rebuilt. Terrain grids and hull meshes are host assets, registered again after a swap under the same ids.
- **Capabilities:** `STATE_SAVE | BATCH_JOBS | DETERMINISTIC | DEBUG_SNAPSHOT`.

## 6. C ABI

The contract is `native/systems/water/include/ages/ages_water.h`. In outline:

| Group | Functions |
|---|---|
| Defaults | `default_world`, `default_wave_gen`, `default_body`, `default_buoyancy` |
| World | `world_create`, `world_destroy`, `world_set` |
| Waves | `waves_create_generated`, `waves_create_explicit`, `waves_destroy`, `waves_get` |
| Assets | `terrain_register`, `terrain_unregister`, `hull_register`, `hull_unregister` |
| Bodies | `body_create`, `body_set`, `body_destroy`, `body_info`, `exclusion_set` |
| Queries (READ) | `query` |
| Buoyancy | `floater_create`, `floater_set`, `floater_destroy`, `step_begin`, `step_range`, `step_end` |
| Surface | `surface_build`, `surface_select`, `gpu_data`, `info_bake_range` |
| Debug | `debug_snapshot` |

**Buoyancy frame:**
1. `step_begin(world, time, dt, states[N])` (MAIN): validates handles (each floater at most once), stores the inputs.
2. `step_range(first, count, results)` (RANGE): per floater, finds the water, computes force, torque, drag accelerations and pontoon bitmasks.
3. `step_end` (MAIN): commits the in-water masks.

The host applies `force` and `torque` as forces and `accel` and `angular_accel` as accelerations, which matches the two ways upstream applies them.

## 7. Unity binding and editor tools

Package `com.twest.ages.water` (depends on `com.twest.ages`, `com.twest.ages.editor`, Burst, Collections, Mathematics, URP).

**Runtime components** (`Component/AGES/Water/…`):

| Component | Purpose |
|---|---|
| `AgesWaterManager` | One per scene: owns the world, gathers bodies and floaters, runs the step in `FixedUpdate` through jobs, applies forces. |
| `AgesOcean`, `AgesLake`, `AgesRiver` (base `AgesWaterVolume`) | Spline points with width, depth and velocity; wave asset; shading material. |
| `AgesWaterExclusion` | Box where there is no water (a boat hull, a tunnel). |
| `AgesBuoyancy` | Pontoons or shapes on a `Rigidbody`, or on an `AgesBody` through the optional bridge. |
| `AgesWaterSurface` | Draws the selected tiles for each camera. |
| `AgesWaterQuery` | Script API: batched `QueryAsync` and a single-point helper. |

Component names avoid the generated handle types (`AgesWaterWorld`, `AgesWaterBody`, `AgesWaterFloater`, `AgesWaterWaves`).

**Assets** (`Assets/Create/AGES/Water/…`): `Water Waves`, `Water Material Profile`, `Buoyancy Preset`.

**Editor** (follows `docs/EDITOR-UX.md`, uses `Ages.EditorKit`):
- Inspectors for every component and asset, with inline validation and fix buttons.
- Scene tool `WaterSplineTool` (an `EditorTool`): add, move, delete spline points; tangent handles; width, depth and velocity handles; flow arrows.
- Pontoon handles on floaters, with live submerged volume in Play mode.
- Windows: `Window/AGES/Water/Wave Editor` (parameters, plot of a cross-section, preview), `Window/AGES/Water/Water Debugger` (bodies, floaters, timings, library status).
- `GameObject/AGES/Water/{Ocean, Lake, River, Floating Box}` and a sample scene.

**Rendering (track E, built):**

- `AgesWaterSurface` (one per scene, on the manager's object) builds the tile tree (`surface_build`), reads `gpu_data` into two structured buffers, and for each camera selects tiles with its frustum planes (`surface_select`). It also bakes a depth and flow map (`info_bake_range`, 64 to 1024 texels over the water area) so waves fade out in shallow water as they do for queries.
- `AgesWaterRendererFeature` (URP, RenderGraph) holds two passes. The surface pass runs before transparents and draws every tile, one instanced draw per tile density. The underwater pass runs after transparents when the camera is below the surface (a query at the camera decides) and puts the whole frame through the water volume.
- `AgesWaterSurface.shader` displaces each grid vertex by the same Gerstner sum as the CPU (`AgesWaterGerstner.hlsl`, from `GerstnerWaveFunctions.ush`), morphs odd vertices towards the coarser grid and always collapses odd vertices on the tile edge, so tiles one level apart share edges with no cracks. The pixel stage uses the single-layer water volume model (`AgesWaterVolume.hlsl`, from `SingleLayerWaterShading.ush`): scattering and absorption per metre, Schlick phase, refraction of the scene behind scaled by thickness, light attenuated by depth below the surface; plus Fresnel reflection of the environment, sun glints, ripples and foam at shores and on crests.
- `AgesWaterMaterialProfile` (`Assets/Create/AGES/Water/Water Material Profile`) sets the look. **Each body has its own look:** a body uses its own `materialProfile`, else the Water Surface's, else the defaults, and may tick `lookOverrides` (roughness, ripples, clarity, tint, foam, caustics, reflections) to differ from a shared profile. `AgesWaterSurface` packs one look per native body index (`AgesWaterLook.Pack`, eight float4 each) into a structured buffer the shader reads by the tile's body, so a river and a lake in one scene are drawn in one pass with different water. The underwater pass uses the look of the body the camera is in.
- **Rivers:** flat, with no waves. The ripple normals are carried along the flow map (flow along the spline, baked into the depth and flow texture) with two alternating layers so they stream downstream without smearing, and stretch along fast current (`flowRippleSpeed`, `flowStretch`).
- **Caustics:** for each scene point seen through shallow water the sun ray is followed up to the surface and a caustic pattern is read there (warped by the ripples); it brightens the scene behind the water, fading with depth under the surface, at the shore and in shadow.
- **Screen-space reflections:** the pixel stage marches the reflected ray against the depth the scene wrote before the water (jittered steps, binary refinement, thickness test) and takes the colour from the opaque copy; where it hits it replaces the environment probe by the hit confidence (screen edge, facing, distance), elsewhere the probe is kept. Needs the depth and opaque textures, as the surface already does.

Known limits: reflections see only what is on screen and in front of the water (no off-screen or back-facing geometry, nothing transparent); caustics are procedural and cast no shadows of objects in the water; rivers are drawn flat, with no waves; rivers are drawn flat (their waves are off, flow only moves ripples and drives foam); no screen-space reflections or caustics; the depth and flow map is a fixed grid over the area, so a very large area gives coarse shore fading; several steep waves differ a little from the CPU surface because upstream's CPU query corrects each wave's horizontal motion on its own while the shader draws the true sum (`native/systems/water/tests/gpu_parity.cpp` and the Unity test `TheShaderWaveSumMatchesTheCpuQuery` bound the difference).

## 8. Dependencies on systems already on main

| System | Use | Hard or optional |
|---|---|---|
| core, loader, `ages_core`, binding generator, `com.twest.ages` | everything | hard |
| `com.twest.ages.editor` | editor tools | hard |
| `phys` (`com.twest.ages.physics`) | floaters on `AgesBody` (`AddForce`, `AddTorque`, velocities) | optional: assembly behind a version define |
| `sky` (`com.twest.ages.sky`) | fog and aerial perspective on the water surface | optional: shader keyword |
| `geom`, `terrain` | none (Unity Terrain heights are baked into a height grid by the binding) | none |

Without `phys`, floaters drive Unity's `Rigidbody`. The native libraries never link each other.

## 9. Tests

Native (`native/systems/water/tests/`, one executable each):

| Test | Checks |
|---|---|
| `gpu_parity` | the wave sum the shader draws (written out in C++ line for line) against the CPU query: exact for flat waves, within 4 % of the amplitude for a steep single wave; depth attenuation; GPU struct sizes |
| `wave_reference` | generator and evaluation against values worked by hand from the source formulas; same seed, same waves |
| `query_rules` | each depth and plane rule per body type, exclusion, islands, overlap choice |
| `buoyancy_sphere` | cap volume at 0, half, full; a box at rest floats at the depth Archimedes predicts |
| `buoyancy_shapes` | hull and box volumes, torque sign when tilted, drag opposes motion |
| `spline` | closest point, width and depth interpolation |
| `surface_select` | tiles cover the water exactly once, levels differ by at most one between neighbours |
| `space_invariance` | Z-up right-handed host gives the same results as a Y-up left-handed one |
| `state_roundtrip`, `fuzz_state`, `fuzz_assets`, `incompatible_state` | state and asset blobs are untrusted |
| `range_split` | any split of `step_range` and `info_bake_range` gives identical bytes |

Plus an `ages_host_cli` scenario with a hot-swap during a floating-box run, and Unity edit-mode and play-mode tests (layout, component round trip, a box settling on a lake, shaders compile).

## 10. Validator

`Tools/AGES/Water/Validate All` and the issue lists in inspectors:

| Check | Fix offered |
|---|---|
| River with fewer than 2 points, lake or ocean with fewer than 3 | add points |
| Self-intersecting lake or ocean outline | none (ping) |
| Width or depth ≤ 0 | set default |
| Wave steepness sum that folds the surface (Σ steepness > 1) | scale steepness |
| Floater with no rigid body, kinematic body, or no pontoons or shapes | add component, add 4 pontoons |
| Pontoons in a line or all one side of the centre of mass | spread pontoons |
| Non-convex or over-limit hull | use bounds box |
| URP renderer without `WaterRendererFeature`, or depth/opaque texture off | add or enable |
| Ocean or lake over terrain with no height grid | bake from terrain |

## 11. Milestones

1. **M1:** waves, lake and ocean queries, pontoon buoyancy, a flat-shaded displaced surface: a box floats on moving waves.
2. **M2:** rivers with flow, shape buoyancy, level-of-detail tiles, full water shading, underwater pass.
3. **M3:** editor tools, validator, sample scene, `phys` and `sky` bridges, Terrain carve tool.

## 12. Risks

- Upstream "water bodies" assume the landscape was carved to match; without carving, a lake on flat terrain is invisible under it. The validator and the M3 carve tool cover this.
- GPU and CPU waves must stay in step, or boats hover above or sink into the drawn surface. One wave data layout, one time source, and a test that compares them.
- Drag limits in the shape path depend on mass and inertia from the host; wrong inertia makes objects jitter.
