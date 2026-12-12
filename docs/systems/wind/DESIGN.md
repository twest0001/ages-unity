# Wind and vegetation: design (`ages_wind`)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES) system **wind**. It covers a wind field (global wind, wind sources, force volumes, push capsules, velocity volumes), per-bone vegetation bending for instanced skinned foliage, a bake that derives bone physics from a mesh, and the procedural foliage ecosystem simulation.

| Header | Who | What |
|---|---|---|
| `native/systems/wind/include/ages/ages_wind.h` | public ABI (ours, MIT) | function table, descriptors, output records |
| `native/systems/wind/src/wind_asset.hpp` | internal (ours) | the skeleton blob layout: the bake writes it, the sim reads it |
| `native/systems/wind/src/wind_split.hpp` | internal (ours) | the bake and foliage functions the cook side hands to our table |

**Source:** Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, in the local UE 5.9.0 source tree (§11).

---

## 0. Decisions at a glance

1. **The simulation runs on the CPU, in the native library.** UE evaluates bone wind in compute shaders for its mesh pipeline. We run the same per-bone maths in C++ as job-safe range calls and hand the engine one buffer of bone transforms; the engine only skins in the vertex shader. Reasons: the cardinal pool is small (8 × bones per species), the result is testable and deterministic without an engine or GPU, state survives hot-swap, and gameplay can read it. A GPU compute port of the same kernels is a later milestone (§10 M4), only if measurements ask for it.
2. **UE's two-tier model is kept.** Each species has 8 shared **cardinal tracks** (one per yaw octant). Instances inside a force volume, push capsule or active velocity volume are **promoted** to their own track, and demoted with a grace period and a fade.
3. **One wind field for everything.** Foliage, gameplay queries, grass shaders, cloth or particles read the same sources, through `sample` and `sample_grid`.
4. **The bake is in the library.** The host passes flat arrays (positions, triangles, dominant bone per vertex, bone hierarchy, simulation groups); the library writes a versioned asset blob. No engine mesh type crosses the ABI.
5. **Placement is separate from rendering.** The ecosystem simulation returns instance transforms. The host ground-projects them with its own raycasts and renders them however it likes. Instance painting, HISM and terrain grass are not part of this system.
6. **No SpeedTree code, ever** (§2.4).
7. **Units:** positions in host units and host axes (`ages_space`); physics in SI (m/s, Pa, kg, m², s); angles in radians.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Plugin, world, global wind (slew, flutter ramp), directional and point sources, `sample`; skeleton asset load; cardinal tracks with sway + flutter; FK; `update_begin` / `simulate` / `update_end`; state and hot-swap |
| M2 | Forces (radial, directional, swirl, cone), temporal events, propagation history, push capsules, velocity volumes; promotion, demotion, fade; per-instance tracks |
| M3 | Bake from mesh; ecosystem simulation and placement filters |
| M2–M3 | Unity package: components, species asset and cook, skinned instanced renderer, shaders, editor windows, validator |
| M4 | Later: stylized stateless mode (UE `DynamicWind.Mode 0`), GPU kernels, directional aerodynamics, auto-rig for static trees |

## 2. Port map

**PORT** = algorithm ported into `epic/`. **ADAPT** = ported but restructured. **OWN** = our code. **SKIP** = not used. DynamicWind paths are relative to `Engine/Plugins/Experimental/DynamicWind/`.

### 2.1 DynamicWind (73 files, about 30k lines)

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Shaders/DynamicWindEval.usf`: oscillator setup and integrators (sway, flutter), soft limit and hard clamp | **PORT** → C++ | exact exponential integrators, so stable at any dt |
| `DynamicWindEval.usf`: `ComputeWindFieldTorque` (drag, vortex shedding, turbulence, gust envelope), shed-band phase bank | **ADAPT** | the sampled `WindTexture` becomes our own seeded tileable noise (OWN, in `src/`) |
| `DynamicWindEval.usf`: `AccumulateExternalTorque` (force bases, falloff, push capsules), external volume torque | **PORT** → C++ | |
| `DynamicWindEval.usf`: temporal events (Friedlander, pulse, burst), history selection, propagation compression | **PORT** → C++ | history selection and compression not written yet |
| `DynamicWindEval.usf`: `IntegrateCS` / `ConcatenateScatterCS` (state update, FK, bone velocity) | **ADAPT** | per area: integrate all bones from last frame's parent state, then FK. Leaf-path scattering becomes a parent-before-child loop |
| `Shaders/DynamicWindEval.usf` `EvaluateCardinalBoneRotation` | **PORT** (M4) | stylized mode only |
| `Shaders/Shared/DynamicWindCommon.h`, `DynamicWindUtils.ush` | **ADAPT** | constants and bit packing; we keep plain floats |
| `Shaders/DynamicWindReconcile.usf`, `Cull.usf`, `Sweep.usf`, `Init.usf` | **ADAPT** | promotion triggers, grace period, fade, cardinal seeding, slot reclaim. GPU hashing and UE virtual geometry culling become CPU overlap tests |
| `Shaders/DynamicWindOccupancy*.usf`, `OccupancyCommon.ush` | **OWN** | a coarse min/max block grid built when a volume is set |
| `Shaders/DynamicWindEmit.usf`, `SceneWrite.ush`, `InstanceOverlap.ush`, `DebugView.usf` | **SKIP** | renderer plumbing and debug drawing |
| `Source/DynamicWind/Private/DynamicWindProvider.cpp`: `DynamicWindResolveBonePhysics`, length ramp, settling-time and stiffness coupling, `WriteBoneDataForSkeleton`, console-variable defaults | **PORT** | modal-frequency path SKIP (needs authored radii) |
| `Private/DynamicWindSkeletalData.cpp`: simulation groups, base→tip tapers, bone chains, influence | **PORT** | UObject and DDC parts SKIP |
| `Private/DynamicWindForceComponent.cpp`, `DynamicWindForceHistory.{h,cpp}`, `DynamicWindPushCapsuleComponent.cpp`, `DynamicWindSubsystem.cpp` | **ADAPT** | defaults, history recording, velocity-volume registry |
| `Public/DynamicWindParameters.h` | **ADAPT** | field set and defaults |
| `Private/DynamicWindMeshAnalyzer.{h,cpp}`, `DynamicWindMeshBoneDataCompiler.{h,cpp}` | **ADAPT** | per-bone mass, area, inertia, centre of pressure, subtree sums, longest path, wood/leaf classification, mass floor |
| `Private/DynamicWindProjectedAreaFit*`, occlusion ray tracing and SH in the analyzer | **SKIP** | only feeds directional aerodynamics, which we leave out |
| `Private/DynamicWindDebugView.cpp`, `TracksHUD.cpp`, `Stats.cpp`, `*Tests.cpp` | **SKIP** | our own debug window and tests |
| `Source/DynamicWindEditor/**`, `Resources/**` (USD, JSON import, Slate panels) | **SKIP** | our own UI Toolkit editors |
| `Docs/WindSimulationGuide.md` | read only | the best description of the tuning model |

### 2.2 Classic wind sources

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Engine/Source/Runtime/Engine/Public/SceneProxies/WindSourceSceneProxy.h`, `Private/WindDirectionalSource.cpp` (`FWindData`, `FWindSourceSceneProxy`, component defaults) | **PORT** | directional and point sources, strength weighting, point falloff |
| `Engine/Source/Runtime/Renderer/Private/RendererScene.cpp`, **only** `GetWindParameters*` and `GetDirectionalWindParameters` | **PORT** | weighted accumulation. Read nothing else in that file: it also includes SpeedTree code |

### 2.3 Foliage (`Engine/Source/Runtime/Foliage`)

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Private/ProceduralFoliageTile.cpp`, `ProceduralFoliageInstance.cpp`, `ProceduralFoliageBroadphase.cpp` | **PORT** | seeding, aging, spreading, collision and shade domination, shade-only second pass, tile-overlap blockers. Quadtree → our uniform grid; iteration is in insertion order, so results are deterministic |
| `Private/InstancedFoliage.cpp`: `UFoliageType` procedural defaults, `GetScaleForAge`, `GetNextAge`, density falloff, and the placement filters (slope, height, align to normal, z offset, random pitch/yaw) | **ADAPT** | curves become 8-point piecewise-linear tables; UE's random stream becomes `ages::Rng`, so seeds do not reproduce UE layouts |
| `ProceduralFoliageComponent.cpp` (tile layout and overlap) | **ADAPT** | read for the neighbour-blocker rule; the host does the tiling |
| `ProceduralFoliageSpawner.cpp`, `*Volume.cpp`, `InstancedFoliageActor`, `FoliageISM*`, `FoliageComponent`, `InstancedGrass`, `InteractiveFoliage*` | **SKIP** | actor/level code; interactive foliage is replaced by push capsules |

### 2.4 Never read, never port

- `Engine/Source/Runtime/Engine/Private/SpeedTreeWind*`, `Public/SpeedTreeWind.h`, any SpeedTree vertex-factory or shader file (`*SpeedTree*`). SpeedTree SDK licence (SCOPE-ALL §2.3).
- UE virtual geometry code of any kind.
- Material-graph wind functions (engine content, not source).

DynamicWind and Foliage carry no `.tps` third-party notices.

### 2.5 Left out, and why

| Left out | Why |
|---|---|
| UE virtual geometry assemblies, leaf-path scattering, GPU cull permutations, deforming hints | bound to UE's renderer |
| Directional aerodynamics, torsion, occlusion SH, modal frequency from authored radii | need data Unity meshes don't carry; optional in UE too. M4 candidate |
| Foliage painting, instance culling, HLOD | Unity terrain details, GPU Resident Drawer, `pcg` and `stream` cover them |
| Landscape grass maps | `terrain` (row 19) |
| Rigging static trees | UE needs skeletons authored in DCC tools too. D ships a height-chain auto-rig for grass and small plants (our own); trees need a skinned mesh |

---

## 3. Folders

```
native/systems/wind/
  CMakeLists.txt                       A
  include/ages/ages_wind.h             ours (contract)
  src/wind_asset.hpp src/wind_split.hpp     ours (internal contracts)
  epic/internal/ages/epic/*.hpp        each track, for its own ports
  epic/wind_sources.cpp                A   classic sources and accumulation
  epic/wind_bone.cpp                   A   oscillators, torque, cardinal and promoted track step, FK
  epic/wind_forces.cpp                 A   force bases, capsules, volumes, temporal events, history
  epic/wind_params.cpp                 A   bone-physics derivation, group tapers, defaults
  epic/wind_lifecycle.cpp              A   promotion, grace, fade, slot reclaim
  epic/wind_bake.cpp                   B   mesh analysis
  epic/wind_foliage.cpp                B   ecosystem simulation and placement
  src/wind_plugin.cpp wind_state.cpp   A   desc, table, handles, state blob
  src/wind_world.cpp wind_math.hpp wind_noise.cpp  A  (ours)
  src/wind_asset.cpp                   A   skeleton blob validation
  src/wind_bake_api.cpp wind_foliage_api.cpp       B   argument checks and glue
  tests/                               A, B, C (file names per area)
native/hosts/cli/scenarios_wind.c      C
native/tests/headers/wind_headers_check.c, check_wind_headers.sh   C
scripts/check_wind_axes.sh             C
Packages/com.twest.ages.wind/          D
```

`epic/` holds only derived files, each with the §1a header. `src/` is ours.

---

## 4. Data model

| Handle | What |
|---|---|
| `ages_wind_world` | one wind field with its species, instances and tracks (usually one per scene) |
| `ages_wind_source` | directional or point wind source |
| `ages_wind_force` | force volume |
| `ages_wind_capsule` | push capsule |
| `ages_wind_volume` | velocity volume (the library keeps a copy of the grid) |
| `ages_wind_species` | one skeleton asset registered in a world, with its tuning groups and track budget |
| `ages_wind_instance` | one placed foliage instance of a species |

**How the winds combine** (our rule): the wind at a point is the world's global wind (m/s) plus the weighted average of the sources that reach it (UE's weighting), plus force and volume contributions. Cardinal tracks see the global wind and directional sources only.

Descriptors are POD structs with `size`/`version`, copied, validated and clamped on create/update. A non-finite value is `AGES_ERR_INVALID_ARG`.

**Skeleton asset blob** (written by `bake_skeleton`, read by `species_create`): header (magic `AGWS`, version, bone count, group count, skeleton height, bounds radius, CRC-32), then per bone: parent index (parents come first), group, chain ratio, trunk flag, bind position (m) and rotation, and the physics inputs UE derives at bake time (segment length, longest path arc length, subtree mass, inertia, drag area, centres of mass and pressure, leaf fraction, shedding coefficient). Untrusted input: fully validated.

**Tuning groups** (`ages_wind_group`, per species, changeable at run time without rebake): trunk flag, base/tip frequency scale, base/tip settling-time scale, base/tip max bend (rad), tip falloff power, length-frequency variation, flutter frequency, wind response scale, stiffness compensation scale. Project-wide defaults (UE console variables) are `ages_wind_tuning` on the world.

---

## 5. Frame and threading

```
update_begin(world, dt, out_info)             MAIN
    time, wind slew, shed-band phases, source/force history, volume grids,
    promotion and demotion, track table; out_info gets cardinal_count, track_count, bone_count
simulate(world, first, count, bones)          RANGE   over [0, cardinal_count)   — job 1
simulate(world, first, count, bones)          RANGE   over [cardinal_count, track_count) — job 2, after job 1
update_end(world)                             MAIN
instance_bone_offsets(world, instances, out)  READ    where each instance's bones start in `bones`
```

- Fading tracks read their cardinal track's state, hence the two passes with a dependency between them.
- Per-bone integrator coefficients depend only on species, bone and dt, so `update_begin` computes them once per species and every track reuses them.
- A RANGE call writes only its own tracks' state and their bone slice. No allocation in `simulate`.
- `sample` is READ.
- `bake_skeleton`, `foliage_simulate` and `foliage_place` are READ (pure apart from the host allocator), so a host may run them on a worker.
- Capabilities: `STATE_SAVE | BATCH_JOBS | DETERMINISTIC`. No `parallel_for` fan-out.

**Output record** `ages_wind_bone_xform` (32 bytes): rotation quat, translation, pad. `skinned = rotate(rot, bind_pos) + trans`, in the instance's local space, host units. The host keeps last frame's buffer for motion vectors; tracks flagged `NEW` have no history, so the host copies current to previous.

**Cost (estimate, not measured):** a bone step is a few dozen float operations plus the noise lookups. 10 species × 8 octants × 200 bones = 16k bones, and 256 promoted tracks × 200 bones = 51k bones. We record real numbers; until then no performance claim is made.

---

## 6. Axes, units and determinism

- UE assumes Z-up, X-forward, left-handed, centimetres. Every up/forward read goes through `ages_space`; the sim works in metres internally and converts at the boundary with `meters_per_unit`. `.z` reads in derived code need `AGES-AXIS-OK: <reason>`; `scripts/check_wind_axes.sh` enforces it.
- Slice `k` is an instance whose yaw (right-hand rotation about `space.up`, in the host's own quaternion convention) is nearest `k × 45°`. The local wind is the world wind rotated by the inverse.
- Forward kinematics composes parent then local (`global = quat_mul(parent_global, local)`): in force mode the torque is converted into parent space before integration and the local rotation is the bend alone, so no UE operand order is relied on. UE's `QuatMultiply` (`Engine/Shaders/Private/Quaternion.ush`, not read, **unverified**) only matters for the optional stylized mode (M4). Pin the order with an FK test (parent yawed 90°, child bent about one parent-space axis).
- `wind_math.hpp` provides deterministic `exp`, `log2`, `pow`, `tanh` (ours); `ages::dmath` already has sin/cos/sqrt. No libm transcendentals in the sim or the foliage code.

## 7. State and hot-swap

Chunks: `WNDW` (world, tuning, wind, slewed values, time, phase bank), `WNDS` (sources, forces with events and history, capsules, volume descriptors), `WNDP` (species descriptors, groups, asset ids), `WNDI` (instances), `WNDT` (tracks and per-bone oscillator and world state).

Host-owned assets: skeleton blobs are re-registered by `asset_register(asset_id, bytes)` before `state_load`, as ARCHITECTURE §3 step 4 describes. Velocity grids are not saved: the volume stays registered but silent until the host sends data again. After a swap a run continues bit for bit (the scenario checks this, with volumes re-sent).

## 8. Dependencies on systems already on `main`

| Needs | For |
|---|---|
| core, loader, `ages_host_cli`, binding generator, `com.twest.ages` | everything |
| `com.twest.ages.editor` | windows and inspectors |
| optional, connected by the host only: `pcg` (instance source), `stream` (foliage per cell), `sky` (cloud wind offset reads `sample`), `phys` / PhysX (capsules from bodies) | samples and glue; no native link |

---

## 9. Unity binding (`Packages/com.twest.ages.wind`)

**Runtime**
- `WindWorld` (component): global wind, tuning, owns the native world and the job chain of §5 (two `IJobParallelFor` with a dependency), uploads bones to a `GraphicsBuffer` (current and previous).
- `WindSource`, `WindForce`, `WindCapsule`, `WindVelocityVolume` (components).
- `WindSpecies` (ScriptableObject): source skinned mesh, bone→group mapping by name pattern, group tuning, track budget, cooked blob.
- `WindFoliageRenderer`: instances of species, drawn with `Graphics.RenderMeshIndirect`; per-instance data = transform + bone offset. Instances come from a list, a `FoliagePatch` or the host's own code.
- `FoliageEcosystem` (ScriptableObject, types and curves) and `FoliagePatch` (component): runs `foliage_simulate`, projects with `RaycastCommand`, `foliage_place`, stores the result.
- `WindZoneBridge`: feeds a Unity `WindZone` in as a source.

**Shaders** (our own, MIT): `ShaderLibrary/ages_wind_skin.hlsl` (linear-blend skinning from the bone buffer, with previous positions) and a URP Lit instanced shader plus Shader Graph custom-function wrapper; `ages_wind_field.hlsl` samples a `sample_grid` 3D texture for non-skinned grass.

**Editor** (`docs/EDITOR-UX.md`)
- `Window/AGES/Wind/Wind Species` — import a skinned mesh, auto-assign groups, per-group tuning with a frequency-vs-chain-length `PlotView`, preview, cook status.
- `Window/AGES/Wind/Wind Debugger` — live wind at the cursor, source and force list, track table (cardinal/promoted/fading), budget use, timings, `NativeLibraryStatus`.
- `Window/AGES/Wind/Foliage Ecosystem` — types, curves, tile preview (top-down), generate/clear.
- Scene overlay and gizmos: wind arrows, source/force/capsule/volume handles with Undo.
- Menus under `GameObject/AGES/Wind/` and `Assets/Create/AGES/Wind/`; `AgesInspector` for every authoring type; icons.

**Make Foliage Sway (placed plants, no cook).** Added after M3 for scenes that already have plant meshes (the Sponza test scene): `Ages.Wind.Editor.MakeFoliageSway` finds plant renderers (leaf material names, cut-out or two-sided URP Lit materials, plant object names, leaf-card geometry) and gives them `AGES/Wind/Foliage Sway Lit` copies of their materials plus an `AgesFoliageSway` component (shape numbers by size class: potted, shrub, ivy). The sway is in the vertex shader (`ShaderLibrary/ages_wind_sway.hlsl`, injected by redefining `TransformObjectToWorld`, `TransformObjectToHClip` and `GetVertexPositionInputs` before the URP Lit pass files, so forward, GBuffer (the Sponza renderer is deferred), shadow, depth and depth-normals follow the leaves). Bend weight is the vertex height inside the renderer's world bounds; the gust is one global vector per frame, the stronger of `WindWorld.Sample` and the Cloth Wind sampler (found by name, so there is no dependency on the cloth package). Decisions: GPU sway rather than bone wind for placed meshes (bone wind needs a cooked species and instanced skinned foliage; a placed pot plant would pay a cook, a bone buffer and a custom renderer for no visible gain); virtual geometry cannot deform, so the tool disables the Virtual Geometry Renderer of a plant it draws and enables the ordinary mesh (reverted by Revert; the automatic virtual geometry setup skips alpha-tested materials, so leaf cards are usually ordinary meshes already); batching-static plants lose the flag (restored on Revert). No motion-vector pass yet. Measured on the Sponza test scene (19 plants, 27,841 vertices, deferred URP, 1080p, 600 frames each, unthrottled, same camera): median frame 29.3 ms without and 28.5 ms with sway (other runs: 26.7 vs 27.4 ms, and 21.4 vs 20.3 ms at the calm 0.3 m/s used for the video), so the cost is inside run-to-run noise (about 1 ms) and the shader work is estimated at well below the 0.3 ms target (27.8k vertices times five passes of about 40 ALU). Tests: `MakeFoliageSwayTests`.

---

## 10. Tests and validator

**ctest** `ages_wind_<name>` (owner of each in the track briefs): `sources` (weighting, point falloff, no-source default), `oscillator` (settling time, soft limit, hard clamp, stable at 10 fps and 240 fps), `torque` (force grows with speed², zero wind is zero), `space_invariance` (right-handed Z-up and left-handed Y-up give mirrored-identical bone results), `fk_order`, `forces` (each basis and event envelope), `lifecycle` (promote, grace, fade, budget), `range_split` (any split of `simulate` gives the same bytes), `state_roundtrip`, `fuzz_state`, `fuzz_asset`, `validation`, `defaults_match_ue`, `bake_cylinder` (mass and inertia of a known rod), `bake_leaf`, `foliage_determinism`, `foliage_domination`, `foliage_place`.

**CLI scenario** `wind`: three species, 500 instances, a gust cycle, a moving capsule and force, swaptest with equal hashes.

**Unity validator** `Ages.Wind.Editor.Validation.WindValidation.Run` (batch), printing `AGES-PASS`/`AGES-FAIL`: bindings layout, cook, a rest-pose render with zero wind equals the unskinned mesh, bones move under wind, promotion under a force, hot-swap mid-run, `editor.audit`, `editor.windows`, `editor.undo`.

## 11. Source files in the local UE 5.9.0 source tree

Fetched : `Engine/Plugins/Experimental/DynamicWind/**`, `Engine/Source/Runtime/Foliage/**`, `Engine/Source/Runtime/Engine/Public/SceneProxies/WindSourceSceneProxy.h`, `Engine/Source/Runtime/Engine/Private/WindDirectionalSource.cpp`, `Engine/Source/Runtime/Engine/Classes/Components/WindDirectionalSourceComponent.h`, `Engine/Source/Runtime/Renderer/Private/RendererScene.cpp`. Not fetched: `Engine/Shaders/Private/Quaternion.ush` (only for the stylized mode).

**How far the port map was read (unverified entries).** The sim shader, the parameter resolution, the source accumulation, the mesh analyser's mass and subtree passes, the procedural foliage tile and the force component's defaults were read closely. Entries for `DynamicWindReconcile/Cull/Sweep/Init.usf`, `DynamicWindSubsystem.cpp`, `MeshBoneDataCompiler.cpp` and `ProceduralFoliageComponent.cpp` rest on file names, headers or searches. The whole source is local, so whoever verifies one of those reads it and corrects the map. `DynamicWindPushCapsuleComponent.cpp` and the shader's capsule push have since been read: defaults, lever arm, fallback direction and falloff match. The demote fade is 1 s (the console variable's default in `DynamicWindProvider.cpp`), not the 0.4 s that `WindSimulationGuide.md` states. The promotion pass in `DynamicWindReconcile.usf` has been read too: octant seeding and fade cancel on re-touch match, but UE overlaps an oriented bounding box with each force where ours uses a bounding sphere, so ours promotes slightly earlier. All console variable defaults we copy were compared; only the fade differed.

## 12. Risks

- **Rigged vegetation is rare in Unity projects.** The auto-rig covers grass and small plants only; the sample must ship or generate its own skinned trees.
- **UE's plugin is marked experimental**; its constants may change in 5.10. Re-porting is deliberate (ARCHITECTURE §10).
- **CPU cost with many promoted tracks** on big skeletons; the budget cap bounds it, M4 GPU kernels are the escape.
- **Skinned instancing in URP** needs a custom shader: stock Lit materials won't bend.
- **Patents:** no specific filing is known for this simulation; the SCOPE-ALL §2.1 note (the EULA gives no express patent licence) applies.
