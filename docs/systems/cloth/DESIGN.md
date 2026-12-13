# Cloth: design (`ages_cloth`)

Awesome Game Engine Systems (AGES). The contracts are committed and compile-checked:

| Header | Licence | What it is |
|---|---|---|
| `native/systems/cloth/include/ages/ages_cloth.h` | ours (MIT) | Public C API: config defaults, asset and render-binding cook, asset registry, instances, commands, batched step (RANGE and MAIN), batched render write-back, readback, debug lines, stats. 18 functions, 19 structs |
| `native/systems/cloth/epic/include/ages/epic/ages_cloth_config.h` | UE EULA (derived) | `ages_cloth_config`: the 5.9 cloth and shared-sim config field for field, weight-map target numbering, mass/space/fictitious-force enums |
| `native/systems/cloth/epic/include/ages/cloth/math.hpp` | UE EULA (derived) | Float maths with UE semantics (`Vec3`, `Rotation3`, `RigidTransform3`, `AABB3`, `Matrix33`) |
| `…/ages/cloth/particles.hpp` | UE EULA (derived) | Solver particle and collider SOA views, per-substep context |
| `…/ages/cloth/colliders.hpp` | UE EULA (derived) | internal seam: collider shapes with signed distance, body collision, self-collision |
| `…/ages/cloth/mesh.hpp` | UE EULA (derived) | internal seam: triangle-mesh topology, sim-mesh skinning, mesh-to-mesh render mapping, cook helpers |
| `…/ages/cloth/solver.hpp` | UE EULA (derived) | Deterministic `parallel_chunks`, the fixed rule order, `instance_step` |
| `native/systems/cloth/src/units.hpp` | ours (MIT) | Host units ↔ internal centimetres, host up vector (§8) |
| `native/systems/cloth/src/asset_view.hpp` | ours (MIT) | Layout of the `CLTH`/`CRBD` blobs and their read-only views (§4.2) |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_cloth_headers.sh` (gcc, clang, MinGW; C11 and C++17 for both C headers with `-Wpadded -Werror`; C++17 for the internal headers) prints `AGES-PASS cloth headers`. `scripts/gen_bindings.py` parses `ages_cloth.h` into `com.twest.ages.cloth` (namespace `Ages.Cloth`, no `SYSTEMS` entry needed) and `ages_cloth_config.h` into `Runtime/EpicDerived/Generated/AgesClothConfig.g.cs` with the EULA notice. The layout dump compiles and runs, and every size matches the asserts. Both checks were run in a scratch copy with a temporary package folder.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched file by file into a local copy of the source (§12).

---

## 0. Decisions at a glance

1. **One self-contained system library, `cloth`.** `ages_cloth.so/.dll` holds the solver, collision, mesh and cook code. It does **not** link `phys`'s `ages_physcore`: cloth needs float signed-distance functions on six primitive types (physcore has double queries and no phi), and linking it would chain cloth's schedule to phys M1. Cloth ports the ~2k lines of shape maths it needs into its own `epic/collision/shapes*`. That changes the SCOPE-ALL dependency spine ("cloth depends on phys M1"); see §14.
2. **Port the 5.9 new soft-body evolution (`Softs::FEvolution`), not the legacy `FPBDEvolution`.** In 5.9 the skeletal-mesh path still defaults to the legacy evolution (`p.ChaosCloth.UseLegacyEvolution = true`, `ChaosClothingSimulation.cpp:70`). The new evolution is the one shared with the cloth-asset path. It runs each cloth as an independent group with its own rule lists, which is exactly our instance model, and it carries the newer collision constraint (planar constraints with friction, CCD, proximity stiffness). Legacy *config* semantics stay: as on the 5.9 skeletal path (`bUseLegacyConfig = true`), backstop is disabled when its weight maps are absent, and a LOD without a max-distance map is fully kinematic, as stock 5.9 behaves (an unpainted 5.9 cloth does not move either). Behaviour therefore matches 5.9 with the CVar off, not 5.9 out of the box. The decision is listed for the owner in §14.
3. **Instances are independent, which gives two schedules with identical results.** Each instance owns its particles, constraints and colliders. `step_range` (RANGE) steps a disjoint range of items with no fan-out, so a host can run one job per cloth. `step` (MAIN) fans out across items and inside large cloths through the host `parallel_for` of the core extension (`AGES_CAP_HOST_PARALLEL`, host flag `AGES_HOST_FLAG_FRAME_PARALLEL`). **Cloth needs no further ABI change** (§6.3).
4. **Determinism is a porting rule.** Constraint colour order comes from the mesh only, never from the thread count. 5.9's critical-section appends in self-collision become per-chunk buffers merged in chunk order. Reductions happen after the join in index order. Maths uses `ages/core` dmath, with `-ffp-contract=off` and no fast-math. Serial, `step_range` and `step` at any worker count are bit-identical (§10).
5. **Internal scale is Unreal's (centimetres, float); axes stay the host's.** This keeps every tuned 5.9 constant (0.1 cm kinematic threshold, thicknesses, teleport distance, cull factors, epsilons). Conversion happens once, in `src/`, through `units.hpp`. The few +Z-up sites become `space.up` (§8).
6. **Cook offline, step on cooked data.** `asset_cook` (ANY) builds topology, bending elements, graph colours, tethers (Euclidean or geodesic), inverse masses, LOD embeddings and inverse bind poses into a `CLTH` blob. `binding_cook` (ANY) builds the render embedding (5.9 `FMeshToMeshVertData`) into a `CRBD` blob. The step never builds topology.
7. **Render write-back is a batched CPU RANGE call in 1.0** (`deform_range`: 5.9 `WrapDeformLOD` plus the skinned blend). It writes through strided views straight into the host's vertex stream. A GPU path (our own HLSL compute shader, never the off-limits GPU skin cache code) is a later milestone.
8. **Skipped:** legacy evolution, the linear-system and Newton (force-based) solve and Eigen, ISPC, caches, Dataflow, Chaos fields, buoyancy, the editor, the property-collection facade (replaced by a plain C config struct), cloth-cloth springs, multi-resolution, accessory meshes and morph targets, and complex colliders (level sets, ML level sets, skinned triangle meshes, kinematic triangle meshes). The cloth-asset (panel cloth) runtime path comes later. Full list in §2.5.
9. **Unity: cloth beside the existing physics.** An `AgesCloth` component on a `SkinnedMeshRenderer` holds one instance. `AgesClothWorld` runs the frame: step in `LateUpdate` after animation, then deform jobs, done before rendering. Bone-attached `AgesClothShape` colliders come first; PhysX colliders near the cloth come in as world colliders through `Physics.OverlapBox`. PhysX itself is untouched.

---

## 1. Scope and milestones

| M | Content | Test |
|---|---|---|
| M1 | **Solver core**: maths, particles, evolution with substeps and time-dependent iterations, every non-collision constraint (springs/XPBD springs, stretch-bias and anisotropic springs, bending and bending elements incl. anisotropic and buckling, area, long-range tethers, max distance, backstop, anim drive, shape target, extreme deformation), external forces (gravity, aerodynamics drag/lift/pressure, point-based wind), damping, reference space, velocity scales, fictitious forces, teleport/reset, LOD switch, instance step, state save/load, the CLI scenarios | Hanging-sheet, tether, max-distance and wind scenarios; serial = parallel; `swaptest cloth` |
| M2 | **Collision**: phi for sphere, capsule, tapered capsule, tapered cylinder, box, convex; collider kinematics; soft-body collision with thickness, friction, planar constraints and CCD; world colliders; self-collision (spatial hash, collision springs, intersection contour, sphere variant) made deterministic | Sheet on sphere/capsule/box/convex never penetrates beyond thickness; fast-moving capsule with CCD; folded sheet self-collision without pass-through; bit-identical repeats |
| M3 | **Mesh and render**: asset cook (validation, topology, bending elements, colouring, tethers, masses, LOD embeddings), binding cook (mesh-to-mesh, multiple influences, smooth transitions), skinning, `deform_range`, blob formats and validation, debug lines | Cook determinism (same bytes); render vertices follow the sim within 1e-4 L; fuzzed blobs never crash; LOD switch keeps the shape |
| M4 | **Unity**: package, components, assets, editor tools (asset creation, weight painter, collider editor, live preview, debugger), sample, validators | Sample scenes run headless with `AGES-PASS` validators; 32-cape crowd timing |
| later | GPU render write-back (own HLSL), cloth-asset (panel cloth) runtime path with its property facade, complex colliders (level sets, skinned triangle meshes), accessory meshes and morph targets, multi-resolution, cloth-cloth springs, force-based solve (Eigen, MPL-2.0, allowed unmodified), ISPC-equivalent SIMD | — |

---

## 2. Port map (UE 5.9 → AGES)

Verdicts: **PORT** keeps 5.9 structure and maths (renamed, de-virtualised, our containers). **ADAPT** keeps the maths and behaviour but changes the shape (per-instance, C config, no engine types). **OWN** is our code. **ENGINE** is reimplemented by the binding. **SKIP** is not ported. Paths: `Chaos/` = `Engine/Source/Runtime/Experimental/Chaos/{Public,Private}/Chaos/`, `CC/` = `Engine/Plugins/ChaosCloth/Source/ChaosCloth/{Public,Private}/ChaosCloth/`, `CSR*` = `Engine/Source/Runtime/ClothingSystemRuntime{Common,Interface}/`. Line counts are `.h + .cpp`.

### 2.1 Solver core (`epic/core/`, `epic/solver/`, `epic/constraints/`, ~29k lines read, ~18k ported)

| UE 5.9 | Lines | Verdict | Notes |
|---|---|---|---|
| `Chaos/SoftsEvolution` | 1,197 | PORT | `AdvanceOneTimeStep` order (`solver.hpp`). One group per instance; `PhysicsParallelFor` over groups → instance items; inner loops → `parallel_chunks`. Drop the linear-system branch |
| `CC/ChaosClothingSimulationSolver` | 3,230 | ADAPT | Solver-level per-frame work moves into `instance_step`: old/new swaps, `ApplyPreSimulationTransforms`, substep count and dynamic substep dt, alpha interpolation, extreme-deformation reset, post-step normals. Drop legacy evolution, caches, async, stats, ISPC, buoyancy, complex-collider collection |
| `CC/ChaosClothingSimulationCloth` | 1,706 | ADAPT | LOD data and switch, reference bone space, velocity scales and clamping, fictitious forces, teleport/reset, gravity override |
| `CC/ChaosClothConstraints` | 2,492 | ADAPT | Constraint creation from config and weight maps. Port `CreateForceBasedRules` (in 5.9 it commits the PBD rules to the new evolution too) minus `UpdateLinearSystem*`. Skip `CreatePBDRules` (legacy) and cloth-cloth springs |
| `CC/ChaosClothingSimulationConfig`, `CC/ChaosClothConfig`, `CC/ChaosWeightMapTarget.h` | 1,374 | ADAPT | Property collection → `ages_cloth_config` (already in the derived header). Defaults → `config_default`. Skip `MigrateFrom` and legacy-asset migration |
| `CSRCommon/ClothingSimulation.cpp` (`FClothingSimulationContextCommon::FillDeltaSeconds/FillTeleportMode`), `CSRInterface/ClothingSimulationTeleportHelpers` | 332 | ADAPT | dt clamp to `max_dt`, auto-teleport at 1.5 × `max_dt`, velocity scale, teleport distance/rotation detection, done per item in the library |
| `Chaos/SoftsExternalForces`, `PerParticleDampVelocity`, `VelocityField` | 1,802 | PORT | Gravity, fictitious forces, wind drag/lift/pressure and outer drag/lift, point-based wind, global and local damping |
| `Chaos/PBDSpringConstraints(+Base)`, `XPBDSpringConstraints`, `XPBDStretchBiasElementConstraints`, `XPBDAnisotropicSpringConstraints`, `SoftsSpring.h` | 6,812 | PORT | Edge and XPBD edge, stretch bias (warp/weft), anisotropic springs |
| `Chaos/PBDBendingConstraints(+Base)`, `XPBDBendingConstraints`, `XPBDAnisotropicBendingConstraints` | 3,907 | PORT | Bending springs, bending elements with buckling, anisotropic bending |
| `Chaos/PBDAxialSpringConstraints(+Base)`, `XPBDAxialSpringConstraints.h` | 1,199 | PORT | Area constraints |
| `Chaos/PBDLongRangeConstraints(+Base)`, `XPBDLongRangeConstraints.h` | 875 | PORT | Tethers, applied once per substep (pre-substep rule) |
| `Chaos/PBDSphericalConstraint` | 795 | PORT | Max distance and backstop (legacy backstop flag kept) |
| `Chaos/PBDAnimDriveConstraint`, `PBDExtremeDeformationConstraints`, `PBDShapeConstraints(+Base).h` | 734 | PORT | Anim drive, extreme-deformation reset trigger, shape target |
| `Chaos/PBDStiffness.h`, `PBDWeightMap.h`, `PBDFlatWeightMap.h` | 704 | ADAPT | Weighted values read from the blob's maps; same evaluation (low + (high − low) · map, 5.9 stiffness exponent and frequency mapping) |
| `Chaos/GraphColoring` | 1,202 | PORT | Run at cook time (We call it through our function). Colour order is a function of the mesh only |
| `Chaos/PBDSoftsSolverParticles.h`, `SoftsSolverParticlesRange.h`, `SoftsSolverCollisionParticles(Range).h`, `ParticlesRange.h`, `SoftsSimulationSpace.h` | 366 | ADAPT | `particles.hpp`: per-instance arrays instead of one global SOA |

### 2.2 Collision (`epic/collision/`, ~16k lines read, ~7k ported)

| UE 5.9 | Lines | Verdict | Notes |
|---|---|---|---|
| `Chaos/PBDSoftBodyCollisionConstraint` | 1,915 | ADAPT | Simple-collider path: thickness, friction, proximity stiffness, CCD, planar constraints when iterations > 1. Drop complex colliders and the linear system |
| `Chaos/PBDPlanarConstraints` | 215 | PORT | Friction and planar projection |
| `Chaos/Sphere.h`, `Capsule.h`, `TaperedCapsule.h`, `TaperedCylinder.h`, `Box`, `Convex` (phi parts), `ImplicitObjectUnion` (phi parts), `Plane.h` | ~6,000 read, ~1,500 ported | ADAPT | `PhiWithNormal` and bounds only, in float, as a tagged `Shape` (`colliders.hpp`). No raycasts, no GJK |
| `CC/ChaosClothingSimulationCollider` | 1,254 | ADAPT | Collider building from `ages_cloth_collider` (sphere connections → tapered capsules or the cylinder + spheres union), bone attachment, old/new transforms. Drop LOD-specific complex colliders |
| `CSRInterface/ClothCollisionPrim.h`, `ClothCollisionData` | 472 | ADAPT | Shapes of the public collider struct |
| `Chaos/PBDTriangleMeshCollisions` | 2,234 | ADAPT | Self-collision init: proximities, contour/intersection detection, GIA colours. Critical sections → per-chunk buffers merged in chunk order and sorted (decision 4) |
| `Chaos/PBDCollisionSpringConstraints(+Base)` | 1,124 | PORT | Self-collision response per iteration |
| `Chaos/PBDTriangleMeshIntersections` | 97 | PORT | Contour minimisation pre/post substep |
| `Chaos/PBDSelfCollisionSphereConstraints` | 302 | PORT | Self-collision spheres option |
| `Chaos/HierarchicalSpatialHash.h`, `SpatialHash`, `TriangleCollisionPoint.h`, `Triangle.h` (parts) | 1,747 | PORT | Broad phase for self-collision. Iteration order made independent of hash layout (sort by key) |
| `Chaos/PerParticlePBDCollisionConstraint` | 434 | SKIP | Legacy-evolution collision (reference only) |
| `CC/ChaosClothComplexColliders`, `Chaos/PBDKinematicTriangleMeshCollisions` | 1,153 | SKIP (later) | Skinned triangle meshes, level sets |

### 2.3 Mesh, skinning, render mapping, cook (`epic/mesh/`, `epic/cook/`, ~9k lines read, ~5k ported)

| UE 5.9 | Lines | Verdict | Notes |
|---|---|---|---|
| `Chaos/TriangleMesh`, `SegmentMesh` | 2,681 | PORT (parts) | Adjacency, unique edges, bending elements and crossing edges, point-to-triangle maps, normals |
| `CC/ChaosClothingSimulationMesh` | 504 | ADAPT | `SkinPhysicsMesh` (12 influences, matrices), `WrapDeformLOD` → `mesh.hpp` |
| `CC/ChaosClothingSimulationSkeletalMesh` | 373 | ADAPT | Reading LOD/bone data → cooked blob fields; reference-bone transform |
| `CSRCommon/Utils/ClothingMeshUtils` | 1,544 | PORT | `GenerateMeshToMeshVertData` (single and 5-influence kernels), `ComputeVertexContributions`, averaged normals |
| `CSRCommon/ClothTetherData` | 782 | PORT | Euclidean and geodesic tethers, batches |
| `CSRCommon/ClothPhysicalMeshData`, `ClothLODData`, `PointWeightMap.h`, `CSRInterface/ClothVertBoneData.h` | 820 | ADAPT | Cook inputs → `ages_cloth_lod_desc`. Max-distance kinematic threshold, influence counts |
| `CSRCommon/ClothingAsset` (`BuildLodTransitionData`, `CalculateReferenceBoneIndex` parts) | 2,160 read | ADAPT (parts) | LOD-to-LOD embeddings; the rest is engine asset plumbing |
| `CC/ChaosClothingSimulationAccessoryMesh`, `ChaosClothingPatternData`, `ChaosClothingAccessoryMeshData` | 827 | SKIP (later) | Accessory meshes, patterns |

### 2.4 Engine side (C#)

| UE 5.9 | Verdict | AGES |
|---|---|---|
| `CC/ChaosClothingSimulation` (`IClothingSimulation` glue, 1,211) | ENGINE | `AgesClothWorld` frame loop (§9.1) |
| `CC/ChaosClothingSimulationInteractor`, `CSRInterface/ClothingSimulationInteractor` | ENGINE | `AgesCloth` properties → `instance_set_config` / commands |
| `CSRInterface/ClothingSimulationInstance`, `…Interface`, `…Factory`, `ClothingAssetBase`, `CSRCommon/ClothingAsset` | ENGINE | `AgesCloth`, `AgesClothAsset` |
| `USkeletalMeshComponent` cloth parts (bone gather, teleport API, wind query) | ENGINE | `AgesCloth`, `AgesClothWind` (not read) |
| ClothPainter / cloth editor | ENGINE (own) | Unity weight painter, collider editor (§9.3) |

### 2.5 Skipped

- **Legacy evolution** (`Chaos/PBDEvolution`, 969 lines, and `CreatePBDRules`), decision 2.
- **Linear-system / Newton solve** (`SoftsEvolutionLinearSystem`, `Math/BlockSparseLinearSystem` (Eigen), `Krylov.h`, the `UpdateLinearSystem*` rules). Off by default in 5.9 (`bEnableForceBasedSolver = false`).
- **ISPC kernels.** Scalar paths only.
- **`CollectionPropertyFacade`** (1,568 lines). Replaced by `ages_cloth_config` and per-instance overrides.
- **Caches** (`ClothingSimulationCacheData`, cache adapters), **visualization** (own debug lines instead), **Dataflow**, **Chaos fields**, **buoyancy**, **multi-resolution** (`SoftsMultiResConstraints`), **cloth-cloth springs**, **flesh** (`XPBDCorotatedConstraints`).
- **Off-limits (SCOPE-ALL §2):** GPU skin cache (`GpuSkinCache*`, `GpuSkinVertexFactory.ush` cloth blending). Never read or ported; the later GPU path is our own shader built from `deform_range`'s formula.

### 2.6 Our own code (`src/`, MIT)

`plugin.cpp` (descriptor, table, `query`), `api_*.cpp` (validation, unit and space conversion, handle pool, frame splitting), `state.cpp` (state chunks), `runtime.cpp` and `api_runtime.cpp` (runtime pins, pin forces, tearing; §5.6), `units.hpp`, `asset_view.hpp`, `cmath.cpp` (any float function dmath lacks, deterministic, §6.2), the CLI scenarios, tests, C#.

---

## 3. Libraries and folders

```
native/systems/cloth/
  CMakeLists.txt
  include/ages/ages_cloth.h          ours
  epic/include/ages/epic/ages_cloth_config.h   ours (derived)
  epic/include/ages/cloth/*.hpp      ours (derived internal contracts)
  epic/core/                         math.cpp, colouring, weighted values
  epic/solver/                       evolution, instance step, reference space, LOD switch
  epic/constraints/                  springs, bending, area, tethers, spherical, anim drive, shape, extreme deformation, forces
  epic/collision/                    shapes (phi), collider set, body collision, planar, self-collision, spatial hash
  epic/mesh/                         triangle mesh, skinning, wrap deform
  epic/cook/                         asset and binding cook, tethers, mesh-to-mesh
  src/                               ours: plugin glue (A), state (A), units.hpp + asset_view.hpp (ours), blob validation (C), collider glue (B)
  tests/                             per area (cloth_core_*, cloth_collision_*, cloth_mesh_*, …)
native/hosts/cli/scenarios_cloth.c
Packages/com.twest.ages.cloth/
```

One shared library `ages_cloth` (system name `"cloth"`), linking only `ages_core`. Every `epic/` file is EULA-covered.

**Renames** (ported types use our style): `FEvolution` → `Evolution`; `FClothingSimulationSolver` + `FClothingSimulationCloth` → `Instance`; `FClothConstraints` → `InstanceConstraints`; `FPBDSpringConstraints` → `SpringConstraints`; `FXPBDSpringConstraints` → `XpbdSpringConstraints` (same pattern for every `PBD`/`XPBD` class); `FPBDSphericalConstraint` → `MaxDistanceConstraint`; `FPBDSphericalBackstopConstraint` → `BackstopConstraint`; `FPBDLongRangeConstraints` → `TetherConstraints`; `FPBDSoftBodyCollisionConstraint` → `BodyCollision`; `FPBDTriangleMeshCollisions` + `FPBDCollisionSpringConstraints` + `FPBDTriangleMeshIntersections` → `SelfCollision`; `FVelocityAndPressureField` → `Aerodynamics`; `FTriangleMesh` → `TriangleMesh`; `FMeshToMeshVertData` → `MeshToMeshVertData`; `FClothTetherData` → `Tethers`. No `Chaos` in any name.

---

## 4. Data model

### 4.1 Handles and ids

- `ages_cloth_instance` is a handle from `ages/core` `handle_pool` (index + generation). Stale handles fail with `AGES_ERR_INVALID_HANDLE`; batch calls skip them and report per item.
- Assets and bindings use host-chosen `uint64_t` ids (`asset_register`), like phys geometry: the host re-registers them under the same ids after a swap (§7).
- Bones: the asset lists bone **name ids** (`ages_name_id`), and each instance maps asset bones to its own skeleton order (`instance_desc.bone_map`). Step and deform frames pass `bone_count` component-space transforms per item, in instance order.

### 4.2 Cooked blobs

Layout in `src/asset_view.hpp`: header, a section table sorted by (LOD, tag), 16-byte aligned payloads, FNV-1a-64 content hash. Unknown optional sections are skipped and an unknown required section rejects the blob (the state-chunk rule).

- **`CLTH` (asset):** `CONF` default config, `BONE` name ids, `IBND` inverse bind poses (5.9 `RefBasesInvMatrix`), then per LOD `POSN`, `NORM`, `TRIS`, `INFL`, `INVM`, `EDGE`, `BEND`/`XBND`, `PTRO`/`PTRI` (no `COLR`: constraints are coloured at instance creation), `TETH`/`TETB`, `MAPS`/`MAPT` (weight maps, map-major), `SELF`, and the LOD embeddings `LODU`/`LODD`.
- **`CRBD` (render binding):** per binding, `RMAP` (`MeshToMeshVertData`, one or five per render vertex) and `RINF`; the header's hash field carries the asset's content hash (`AGES_CLOTH_ERR_ASSET_MISMATCH` otherwise).
- Validation checks every offset, count, index range and float before a view is built; views never re-check. Fuzzed in CI.
- Cooking is deterministic: the same descs give the same bytes (no pointer or hash-order dependence; colouring and tether batches are functions of the mesh).

### 4.3 Config

`ages_cloth_config` (derived header) is the 5.9 `UChaosClothConfig` + `UChaosClothSharedSimConfig` field for field, as plain C. Lengths are host units, density kg/m² (5.9's unit), angles radians, booleans `uint32_t`, enums `int32_t`. `config_default` fills the 5.9 defaults converted for the host's `ages_space` (gravity = −`space.up` × 9.80665 m/s²). The asset stores a default config; an instance may supply its own, and `instance_set_config` replaces it at run time (5.9 interactor): stiffness, damping, aerodynamics, velocity scales and thickness apply without a reset; toggles that add or remove constraints rebuild them and keep the particles. Weighted settings (`ages_cloth_weighted`) evaluate as 5.9: `low + (high − low) · map`, or `low` without a map. Weight-map targets keep 5.9's numbering (`AGES_CLOTH_MAP_*`, `EWeightMapTargetCommon` + `EChaosWeightMapTarget`) so painted data keeps its meaning.

### 4.4 Colliders

`ages_cloth_collider`: sphere, capsule, tapered capsule (with optional one-sided normal), box, convex (planes, optional surface points). **Instance colliders** are bone-attached (set at create or with `instance_set_colliders`, copied). **World colliders** come per step in world space in the step frame (Unity fills them from PhysX overlaps), at most 256 per instance (`AGES_CLOTH_STATE_WORLD_COLLIDERS_CLAMPED` when clipped). Both become collision particles whose old/new transforms are interpolated per substep. World colliders have no previous transform on their first step, so they start with zero velocity.

### 4.5 Instances, LODs, commands

An instance = asset + config + bone map + colliders + LOD + flags + user value + teleport thresholds. It starts at the animation pose of its first step. Commands (`instances_command`): enable, disable, reset (5.9 hard reset), set LOD (applied at the next step through the LOD embedding; without embeddings, a reset to the animation pose). `AGES_CLOTH_STEP_NO_SIMULATE` only skins and updates kinematic particles (off-screen), keeping the state valid.

---

## 5. The C ABI

Plugin: system name `"cloth"`, API major 1 / minor 1, state schema 1. Capabilities: `AGES_CAP_STATE_SAVE`, `AGES_CAP_BATCH_JOBS`, `AGES_CAP_HOST_PARALLEL` (once the core extension lands), and `AGES_CAP_DETERMINISTIC` only after the cross-OS check (§10.2). `query` keys: `max_instances`, `max_particles`, `max_render_vertices`, `max_bones`, `max_colliders`, `max_world_colliders`, `max_substeps`, `max_iterations`, `max_pins`, `max_tears_per_step` (the header limits).

### 5.1 Functions (24)

| Class | Functions |
|---|---|
| ANY | `config_default`, `asset_cook`, `binding_cook` |
| MAIN | `asset_register`, `asset_unregister`, `instance_create`, `instance_destroy`, `instance_set_config`, `instance_set_colliders`, `instances_command`, `step` |
| RANGE | `step_range(ctx, frame*, begin, end, worker_index)`, `deform_range(ctx, frame*, begin, end, worker_index)` |
| READ | `asset_info`, `instance_info`, `instance_read_particles`, `debug_lines`, `stats`, `instance_read_pins`, `instance_read_tears` |
| MAIN (minor 1) | `instance_set_pins`, `instance_set_tearing`, `instance_tear_edges`, `instance_write_particles` |

RANGE entries take only pointers and 32-bit integers (Burst BC1064 safe). They never allocate and never call back: per-worker scratch is sized on MAIN (`instance_create`, `instance_set_config`, `SET_LOD`) from `worker_count()`, and an item whose scratch would not fit fails with `AGES_ERR_STATE` in its result.

### 5.2 Versioning

Every desc and frame struct starts `size, version` (`AGES_CLOTH_DESC_VERSION`); the config has its own `AGES_CLOTH_CONFIG_VERSION`. A reader accepts any `size` ≥ the v1 size and reads only fields that the size covers. New fields go at the end (minor version bump). The function table only grows at the end.

### 5.3 Validation

Every exported function validates its arguments (null pointers, counts against limits, enum ranges, finite floats, unit quaternions within 1e-3, bone indices against `bone_count`, convex plane counts) and returns `AGES_ERR_INVALID_ARGUMENT` without touching state. Blobs are untrusted (§4.2). Nothing a host passes may crash the library.

### 5.4 Step order

`instance_step` (`solver.hpp`) follows 5.9: per step, swap old/new animation and collider data, skin the sim mesh, update collider transforms from bones, apply the reference-space transform with velocity scales and fictitious forces, handle teleport/reset. Then per substep (alpha = (s + 1) / n): collider kinematics → animation interpolation → kinematic particles → forces and Euler step with damping → self-collision init → pre-substep constraints (tethers, intersection contour) → PBD iterations (constraints → body collision → self-collision response) → post-step velocity update → post-substep constraints. Then extreme-deformation reset, normals, LOD transition, and the result flags. Substeps: `subdivision_count` (or dynamic substep dt). Iterations per substep: `clamp(round(solver_frequency · dt · iteration_count), 1, max_iteration_count)` (5.9 time-dependent iterations).

### 5.5 Host frame pattern

```
MAIN   commands, creates, destroys, set_config, set_colliders
host   fill ages_cloth_step_frame (items, bones, world colliders, max_dt)
either MAIN step(frame)                         // library fans out via parallel_for
or     RANGE step_range(frame, i, i+k, w) jobs  // host schedules; same results
host   wait
RANGE  deform_range(deform_frame, ...) jobs     // writes vertex streams
host   upload vertex data, draw
READ   debug_lines / instance_read_particles / stats (any time between steps)
```

---

### 5.6 Runtime pins and tearing (minor 1)

Our own code in `src/runtime.cpp`, called from hooks in `epic/solver/evolution.cpp` (marked `AGES`); the constraint sets in `epic/constraints/` gained an `off` mask per constraint and a torn-triangle mask for aerodynamics.

- **Pins** (`instance_set_pins`, at most `AGES_CLOTH_MAX_PINS`): slot i holds a particle at a world target with a strength (0..1], a free radius and a break force. A slot sent again with the same particle keeps its broken state and previous target (so targets glide over the substeps); `TELEPORT` jumps, `REARM` holds again. Pins act only on particles the asset leaves dynamic (a kinematic particle reports `KINEMATIC`). Before the iterations a rigid pin snaps its particle to the interpolated target; during them the particle weighs `kHeavyPin` (100) times more, so springs do not drag it off the target; afterwards its inverse mass is restored.
- **Force readback** (`instance_read_pins`): F = m · Σ correction · scale / dt² per substep, with the heavy mass for the iteration corrections and the real mass for the snap, so the momentum the pin adds is counted once. The state reports the step's mean and peak force (host units, world axes) and the particle position. Four corner pins of a hanging sheet read 249.8 against a weight of 251.05 (0.5%).
- **Breaks** are decided at the end of a step on the mean force, never on a reset step; a broken pin stays released until re-armed.
- **Tearing** (`instance_set_tearing`): after each substep, edges longer than `stretch_limit` × rest length tear (squared lengths, at most `max_per_step` per step). A tear removes the edge's triangles; every spring, bending, element and area constraint touching a removed triangle turns off, and removed triangles take no wind. Edges at a holding pin never tear (the pin's break force decides there). Tethers stop after the first tear, since a rip changes the geodesic distances they keep. `instance_read_tears` lists the tears oldest first; `instance_tear_edges` replays particle pairs (network, save); `AGES_CLOTH_TEARING_REPAIR` mends. Tears belong to a LOD: `SET_LOD` mends them; `RESET` keeps them.
- **Write** (`instance_write_particles`): positions and optional velocities in host space, for network correction; `AGES_ERR_STATE` before the first step; kinematic particles are skipped.
- **Cost** (release, a loaded 18-core server): a 32×32 sheet in a gusting 25 m/s wind steps in 0.26–0.27 ms with four pins and tearing against 0.25–0.26 ms without; no allocation while stepping (the tear list reserves one entry per triangle).

## 6. Threading

### 6.1 The rule

- `step_range` and `deform_range` are RANGE: items in one call or concurrent calls are disjoint instances. An instance may not appear twice in a frame. Deform of an instance never runs during that instance's step.
- `step` (MAIN) may call `host->parallel_for` **only** when the library holds `AGES_CAP_HOST_PARALLEL`, the host sets `AGES_HOST_FLAG_FRAME_PARALLEL`, and the instance lacks `AGES_CLOTH_INSTANCE_SERIAL`. It splits first across items (grain 1), then inside cloths above a particle threshold (constraint colours, skinning, self-collision init) through `parallel_chunks`. No nesting: when the item level fans out, items run their inner loops serially; large single cloths fan out inside. The choice depends only on the frame (item count and particle counts), never on the worker count, so results stay identical.
- Callbacks run library code only: no host calls except profiler zones, no allocation, no nested `parallel_for`.

### 6.2 Determinism

- `parallel_chunks` splits by `count` and `grain` only. Bodies write only their own items or per-chunk scratch indexed by **chunk** (not worker) when the scratch is merged.
- Constraint colouring is computed at instance creation from the mesh (the blob has no `COLR` section). Colours run in order; items inside a colour are independent.
- 5.9 self-collision appends contacts under `FCriticalSection`. Ours writes per-chunk slices merged in chunk order, then sorts by (vertex, triangle). The spatial hash is iterated in key order.
- Floating point: `ages/core` dmath (`sqrt`, `sin`, `cos`, `atan2`), plus anything else 5.9 calls (`acos`, `asin`, `exp`, `pow`, `log`) in cloth's own `src/cmath.cpp`. These are deterministic polynomial implementations tested against libm (≤ 2 ulp); never libm directly. Build with `-ffp-contract=off`, no fast-math. (If `ages/core` later gains these functions, cloth switches.)

### 6.3 ABI: no addition needed

Cloth uses the core extension (commit `c9069c1`, "host parallel_for for MAIN and OBJECT calls (host API v2)"):

```diff
 typedef struct ages_host_api {
     …
     void     (AGES_CALL *parallel_for)(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);
     uint32_t (AGES_CALL *worker_count)(void* user);
     …
+    /* Host API version 2: read only when size covers them. */
+    uint32_t flags;                   /* AGES_HOST_FLAG_*; may change between calls */
+    uint32_t _pad0;
 } ages_host_api;
-#define AGES_HOST_API_VERSION 1u
-AGES_ASSERT_SIZE(ages_host_api, 104);
+#define AGES_HOST_API_VERSION 2u
+#define AGES_HOST_FLAG_FRAME_PARALLEL 1u
+AGES_ASSERT_SIZE(ages_host_api, 112);
+/* ages_plugin.h */
+#define AGES_CAP_HOST_PARALLEL  (1ull << 4)
```

Until that branch reaches `main`, cloth reads `flags` only when `host->size >= 112`, so it runs `step` serially (correct, slower) and `step_range` jobs are the parallel path. No further ABI change is requested.

---

## 7. Hot-swap and state

Swap sequence (ARCHITECTURE §3): the new image initialises → the host re-registers every `CLTH` and `CRBD` blob under the same ids → `state_load` of the old image's `state_save` blob → handles stay valid → the next step continues bit-identically.

| Chunk | Required | Saved |
|---|---|---|
| `CINS` | yes | handle pool (indices, generations, free list order); per live instance in index order: asset id **and content hash** (load fails with `AGES_CLOTH_ERR_ASSET_MISMATCH` if the re-registered blob differs), config (its own size/version, migrated by size), bone map, colliders (+ planes, points), LOD, pending LOD, flags, user, teleport thresholds, pending commands |
| `CSIM` | yes | per instance: particle count; X, V; normals; the animation positions and normals of the last step (they become "old" next step); old collider transforms (instance and world); reference-space transform of the last step and the local-space location; simulated time; last dt and velocity-scale state; teleport/reset state; extreme-deformation flag; last bounds; last iteration/substep counts |
| `CRUN` | no | runtime pins (descriptor, targets, broken state) and the tear list; torn masks are rebuilt from the tears at load |
| `CSCL` | no | self-collision state that persists across steps, if We find any (5.9 recomputes proximities each init; if nothing persists, the chunk is never written) |

- **Not saved:** constraints (rest lengths, lambdas, which reset every substep), colours, tethers, masses and topology are rebuilt from the asset + config at load, deterministically. Per-worker scratch is not saved, and neither are debug records (re-recorded next step) or assets and bindings (host-owned).
- Round trips: save → load into a fresh context → save is byte-identical; continue-after-swap equals the unswapped run bit for bit (`ages_host_cli swaptest cloth`, §10).
- `state_schema_min` = 1. Later schemas migrate chunk by chunk.

---

## 8. Axes and units

1. **Scale:** the solver works in centimetres (UE's scale) in float. `units.hpp` converts at the ABI: k = 100 × `meters_per_unit`. Lengths, positions, thicknesses, distance maps, velocities and accelerations × k; area density kg/m² → kg/cm² (× 1e-4); wind density kg/m³ → kg/cm³ (× 1e-6). Mass, time, angles, PBD stiffness [0, 1], XPBD stiffness in 5.9's unit, damping, drag/lift/pressure coefficients and ratios are unchanged. Nothing under `epic/` converts units and no tuned 5.9 constant is edited.
2. **Axes:** the internal frame is the host's frame, only scaled. Rotations, cross products, capsule segments (p0→p1) and box frames need nothing. The +Z-up sites in the ported set:
   - default gravity `(0, 0, −980.665)` in the solver, the shared config and `config_default` → `−space.up × 980.665` cm/s²;
   - `PBDSphericalConstraint` fallback axis for a zero animation normal → `space.up`;
   - `PBDTriangleMeshCollisions` fallback normal → `space.up`;
   - `ChaosClothingSimulationCollider` default one-sided normal and capsule fallback axes (3 sites) → collider-local, keep, mark `// AGES-AXIS-OK: collider frame`;
   - one site each in the solver, simulation and cloth code (gravity or reference-space fallback) → `space.up`.
   both halves list the exact lines in their SOURCES rows.
3. **Winding:** front face = `cross(b − a, c − a)` (5.9 normals). Unity's winding matches; hosts with the opposite convention flip indices before cooking.
4. **Grep gate:** `scripts/check_cloth_axes.sh` fails on literal axis vectors, `UpVector`/`ZAxisVector`, or `.Z`-as-height patterns in `native/systems/cloth/epic/**` without `// AGES-AXIS-OK: <reason>`, and on any use of `units`/`meters_per_unit` under `epic/`.
5. **Space-invariance test** (`tests/cloth_space_invariance.cpp`, with B's colliders once available): hanging sheet with tethers and wind, cape on capsules, sheet on a box. These run in UE-like (Z-up LH, cm), Unity-like (Y-up LH, m) and Godot-like (Y-up RH, m) spaces; inputs mapped by the basis change and scale, outputs mapped back. Results must agree within 1e-3 relative after 120 steps. Float internals in different bases round differently, so this is a tolerance test, not bit-identity.
6. **Component scale** (uniform and positive): the 5.9 `LocalSpaceScale` model. Particles stay in unscaled component units; world = local space location + scale × particle. World gravity, wind, reference motion and world colliders are divided by the scale on the way in, and positions and bounds are multiplied by it on the way out. Distance settings (max distance, backstop, thicknesses) are component lengths. Non-uniform scale is not supported. Aerodynamic drag and lift are scale-invariant, as in 5.9: the air density is multiplied by the scale, so a scaled-up cloth feels the same air as one authored at that size. Pressure is divided by the scale for the same reason. One difference from 5.9: its `ClothGeometryScale` leaves gravity and wind unscaled; we divide them so world acceleration does not depend on the scale. Tested by `cloth_solver_scale`.
7. **Wind:** only the aerodynamic (per-triangle drag and lift) model is ported. Point-based wind needs a per-frame wind adaption value that `ages_cloth_step_item` does not carry; adding it would be one deliberate ABI change.

---

## 9. Unity binding (`com.twest.ages.cloth`, namespace `Ages.Cloth`)

Generated: `Runtime/Generated/AgesCloth.g.cs` (MIT) and `Runtime/EpicDerived/Generated/AgesClothConfig.g.cs` (EULA notice, its own asmdef folder like other derived bindings). The generated types own the names `AgesClothConfig`, `AgesClothCollider`, `AgesClothInstance`, `AgesClothStats` and others, so the components and assets below use different names. Unity's `ages_space`: Y-up, Z-forward, X-right, left-handed, 1 m per unit.

### 9.1 Components

- **`AgesClothWorld`** (one per scene, auto-created): owns the plugin context through the core binding. Inspector shows max dt (default 1/30 s), schedule (`Step` with host `parallel_for`, or `Jobs` with `step_range`), debug flags and stats. Frame: `LateUpdate` (script order after animation) gathers items, bones (through `TransformAccessArray` jobs: `smr.transform.worldToLocal × bone.localToWorld`) and world colliders, then runs the step and deform jobs. The jobs complete at `RenderPipelineManager.beginContextRendering` (or `Camera.onPreCull` in the built-in pipeline), so the main thread stays free in between. After that it uploads vertex data.
- **`AgesCloth`** (on a `SkinnedMeshRenderer` whose mesh is the cloth): asset, settings (`AgesClothSettings`) with optional per-instance overrides, shapes list, LOD, velocity scale (5.9 `ClothVelocityScale`), teleport thresholds, world-collision layer mask, `Reset()`, `Teleport(bool reset)`, enable/disable. Creates the instance on enable and destroys it on disable.
- **Runtime pins, tearing, particles** (on `AgesCloth`): `AddPin`/`AddPinNearest`, `SetPinTarget`, `AttachPin` (transform, or rigidbody with the pin force applied back in `FixedUpdate`), `SetPinLimits`, `RearmPin`, `TryGetPin`, `PinBroke`; `tearStretch`, `maxTearsPerFrame`, `hideTornTriangles`, `Tears`, `TearEdges`, `RepairTears`, `Torn`; `ReadParticles` (no allocation), `GetParticlePosition`, `FindNearestParticle`, `WriteParticles`. Pins are pushed before the step; pin states and new tears are read after it and the events are raised once every cloth is done. Hidden torn triangles: each render triangle maps to the nearest sim triangle at rest (grid search, built once per LOD); a sim triangle is torn when one of its edges tore.
- **`AgesClothAnchor`**: holds the nearest particle at its transform (or rigidbody) while enabled, with strength, free radius, break force and an `onBreak` event.
- **`AgesClothShape`**: sphere / capsule / tapered capsule / box / convex on a bone transform, with gizmos and handles. Convex shapes take a `MeshCollider`-style mesh and are turned into planes and points at edit time.
- **`AgesClothWind`**: global or box-zone wind with direction, speed (m/s) and gust noise. Each cloth samples it at its bounds centre per frame.
- **World colliders:** for cloths with world collision, `Physics.OverlapBoxNonAlloc` over the last bounds (expanded) collects PhysX `SphereCollider`, `CapsuleCollider`, `BoxCollider` and convex `MeshCollider` (planes cached per mesh) as world colliders, at most 256, nearest first.
- **Render path 1.0:** the `AgesCloth` hides the `SkinnedMeshRenderer` (bones keep animating) and draws a dynamic copy of its mesh with a `MeshRenderer` in the same transform. `deform_range` writes component-space positions/normals/tangents through strided views straight into `NativeArray`s laid out as the mesh's vertex streams; `Mesh.SetVertexBufferData` uploads them, and bounds come from the step result. Vertices with cloth weight < 1 are skinned by `deform_range` (binding influences), so a mixed mesh still works. A GPU path is later work: an own-HLSL compute pass on `GraphicsBuffer`s, checked with the pinned DXC.

### 9.2 Assets (ScriptableObjects)

- **`AgesClothAsset`**: source mesh reference, sim LODs (welded positions, triangles, influences, painted maps per target), bone names and bind poses, reference bone, cook flags, the cooked `CLTH` bytes, and render bindings (`{Mesh, LOD, CRBD bytes}`) with the source hashes they were cooked from. It recooks when the inputs change (the importer compares hashes).
- **`AgesClothSettings`**: every `ages_cloth_config` field with tooltips quoting the 5.9 meaning and unit, presets (Cape, Skirt, Flag, Curtain, Heavy Leather, Silk, and UE 5.9 Skeletal Mesh: the 5.9 defaults plus the legacy backstop; there is no ABI field for it), and a serialization version. Converted with `config_default` as the base, so new fields get 5.9 defaults.

### 9.3 Editor tools

- **Create Cloth Asset** from a selected `SkinnedMeshRenderer` (whole mesh or a submesh). Welds by position (tolerance in mm), optionally takes a separate low-poly sim mesh, cooks, and cooks the render binding.
- **Weight painter** (SceneView): one map per target; paint, smooth, fill and gradient brushes; values in metres for the distance maps and [0, 1] for the others; heat-map display; mirror across a chosen axis; undo; "kinematic below 1 mm" highlight (5.9's 0.1 cm threshold).
- **Shape editor:** handles for `AgesClothShape`; "Fit capsules to bones"; "Create from PhysX colliders" (copies a ragdoll's `Sphere/Capsule/BoxCollider`s on bones into shapes).
- **Live preview:** edit-mode simulation in the SceneView with play/pause/reset, driven from `EditorApplication.update` with the same plugin and the animation pose at the current preview time.
- **Debugger overlay:** toggles for every `AGES_CLOTH_DEBUG_*` bit (drawn with `Handles`/`GL` lines from `debug_lines`; contacts record with `AGES_CLOTH_FRAME_RECORD_DEBUG`), plus a stats window (instances, particles, step and deform ms from `time_ns`).
- **Validators** (menu and batch method): `AgesClothValidator` checks assets (blob valid, bindings match, maps sized), settings ranges and shape sanity. It logs `AGES-PASS`/`AGES-FAIL`.

### 9.4 Import

- From **Unity's built-in `Cloth` component**: max distance (`ClothSkinningCoefficient.maxDistance`) → `MAX_DISTANCE` map; `collisionSphereDistance` → backstop maps; capsule and sphere-pair colliders → shapes; stretching/bending stiffness → settings (documented approximate mapping).
- From **vertex colours**: a chosen channel → a chosen map (common for content authored in DCC tools).

### 9.5 Test sample (`Packages/com.twest.ages.cloth/Samples~/ClothSample`)

All content is procedural (no external assets): a capsule-limbed character with generated meshes and a script-driven bone animation.

1. **Cape run:** a cape with tethers and shoulder max distance, colliders on torso and legs. The character runs a circle and jumps; a teleport button tests teleport and reset.
2. **Skirt:** tapered capsules on the legs, backstop, walk cycle.
3. **Flag in wind:** a pole flag with `AgesClothWind` gusts (drag/lift, point-based wind toggle).
4. **Curtain and spheres:** a curtain with world collision against falling PhysX `Rigidbody` spheres and a box.
5. **Crowd of 32:** 32 capes with a timing HUD and a `Step`/`Jobs` toggle.
6. **Hot swap:** the core binding's swap button while capes move; the cloth keeps moving without a pop.

Batch validators run each scene headless for 600 frames and log `AGES-PASS`/`AGES-FAIL`: no NaN, bounds inside an expected box, two runs give the same state hash, `Step` and `Jobs` give the same hash, and a swap at frame 300 gives the same hash as no swap.

---

## 10. Tests

### 10.1 Native (ctest per area, plus `ages_host_cli`)

- **Solver:** hanging sheet pinned at two corners settles with edge strain < 1% at 60 Hz, 1 substep, 1 iteration (5.9 defaults); tethers keep every particle within tether length × scale + 0.1 cm; max distance and backstop respected within 0.01 cm after the solve; anim drive converges to the pose; XPBD springs match the analytic stretch of a hanging strip within 2%; gravity override and gravity scale; wind drag gives terminal-velocity flutter within 5% of the closed-form drag; teleport keeps the shape relative to the reference bone; reset puts particles on the animation pose; LOD switch keeps the shape within 0.5 cm; time-dependent iteration counts match the formula; serial vs `parallel_for` at 1, 3 and 8 workers vs `step_range` bit-identical over 600 steps; space invariance (§8); state round trip byte-identical.
- **Collision:** each phi function against analytic distance on 100k random points (and against brute force for convex); sheet dropped on sphere/capsule/tapered capsule/box/convex never penetrates deeper than 10% of thickness; friction 0 slides and friction 1 sticks on a slope; a capsule swept at 20 m/s does not pass through a sheet with CCD (and does without); a sheet folded onto itself shows no vertex–triangle pass-through over 300 steps; self-collision results identical across worker counts.
- **Mesh and cook:** cooked bytes identical across runs and threads; tethers match brute-force geodesic distances; render vertices of a binding against its own sim mesh reproduce the sim within 1e-4 L; 5-influence kernel weights sum to 1; skinning matches a reference LBS; fuzzed `CLTH`/`CRBD` blobs (truncation, bit flips, huge counts) never crash and return `AGES_ERR_CORRUPT_DATA`.
- **Runtime (`cloth_api_runtime`):** pins hold and follow, read the sheet's weight within 1%, break and re-arm; pins on kinematic particles and bad arguments; tearing past a limit, replay on a second instance, save/load bit-exact with tears, repair; particle write; the 32×32 storm cost with and without pins and tearing. Unity: `ClothRuntimePinTests` (EditMode).
- **All:** `ages_host_cli swaptest cloth` (2,000 frames, swap every 50, Z-up RH CLI space) MATCH; `readelf -d` NEEDED lists only libc and libm; the Windows DLL imports system DLLs only; `check_cloth_axes.sh`; header check.
- **Performance targets** (release, this machine, measured by `cloth_perf` and reported, not gated): one 1,024-particle cape with 12 colliders at 1 substep × 1 iteration ≤ 0.15 ms single-threaded; 32 such capes ≤ 1.5 ms with 8 workers; `deform_range` of a 10k-vertex binding ≤ 0.1 ms.

### 10.2 Cross-OS

On a Windows machine, run the scenarios on the MinGW build and compare state blobs. Only then set `AGES_CAP_DETERMINISTIC`.

---

## 11. Licence, names and records

- **Folders:** derived code only in `native/systems/cloth/epic/**`. Every derived file starts with the ARCHITECTURE §1a header (5.9.0, tag, commit, original paths) above Epic's notices kept verbatim: the copyright line and the 5.9 "Use of this file is governed by the Unreal Engine End User License Agreement…" line. No MIT or SPDX tag on derived files. `include/`, `src/`, tests, scenarios and all C# outside `EpicDerived/` are ours (MIT).
- **No third-party code in cloth 1.0.** No GPL/LGPL. Eigen (MPL-2.0, unmodified in `third_party/`) is allowed for the later force-based solve; 1.0 doesn't use it.
- **Off-limits code:** GPU skin cache and its vertex factory shader (§2.5) are never read.
- **Names:** never Chaos, Unreal, PhysX or other trademarks in file, type, namespace, package or UI names; "Chaos-style" in docs is fine. Unity types use the `Ages` prefix.
- **SOURCES.md:** each ported file is added (UE path, 5.9.0, tag, commit, what changed).
- **Patents:** PBD/XPBD and long-range attachments are on the FTO list (SCOPE-ALL §7.3, NVIDIA family). No search has been done; it must be arranged before shipping big.

---

## 13. Third-party

| Lib | Licence | Use |
|---|---|---|
| none | — | cloth 1.0 ships only Epic-derived code and ours |
| Eigen | MPL-2.0 (allowed unmodified) | later force-based solve only |

---

## 14. Risks and decisions needed

1. **Evolution choice (decision 2).** We port the new `Softs::FEvolution`; 5.9's skeletal path defaults to the legacy one. Results match 5.9 with `p.ChaosCloth.UseLegacyEvolution 0`, not stock 5.9, which matters only for parity with UE content. Porting the legacy evolution instead (or as well) costs about 1.5k more lines (`PBDEvolution`, `PerParticlePBDCollisionConstraint`, `CreatePBDRules`) and loses the per-instance group model. **Owner: confirm.**
2. **Self-contained cloth (decision 1)** removes the cloth → phys M1 dependency in SCOPE-ALL, at the cost of about 1.5k ported lines of shape phi maths that overlap phys's shapes.
3. **Patents:** PBD/XPBD/long-range attachment FTO (NVIDIA family) before shipping big. No search done.
4. **Core extension landing:** `step`'s fan-out needs the core extension on `main`. Until then `step` runs serially and Unity uses `step_range` jobs. Nothing blocks.
5. **Render write-back cost:** CPU deform plus a vertex upload per cloth per frame. It is fine for the sample's 32 capes; heavy scenes need the later GPU path. The `ages_view` strides already allow writing straight into mapped buffers.
6. **Determinism of self-collision:** the 5.9 code relies on critical sections and hash iteration. The rewrite (sorted merges) can change results slightly versus 5.9, which is acceptable (no bit-parity with UE is promised), but it must hold bit-identity across our schedules.
7. **Float cross-OS determinism:** needs dmath for every transcendental and `-ffp-contract=off`. Until the Windows comparison passes, `AGES_CAP_DETERMINISTIC` stays off.
8. **Unity mesh path:** hiding the `SkinnedMeshRenderer` and drawing a dynamic copy is simple but duplicates the mesh in memory and loses SMR features (blend shapes on the cloth part). The later GPU path fixes it. **Owner: accept for 1.0.**
9. **Cloth-asset (panel cloth) runtime** is deferred. Its property facade and Dataflow-built collections are a separate import path; the evolution chosen here is the one it needs.

---
