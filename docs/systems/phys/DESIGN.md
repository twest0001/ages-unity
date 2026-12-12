# Physics core: design (`ages_phys`)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES). The contracts are committed and compile-checked:

| Header | Licence | What it is |
|---|---|---|
| `native/systems/phys/include/ages/ages_phys.h` | ours (MIT) | Public C API: geometry cook/register, materials, worlds, bodies and shapes, commands, joints, step, batched queries, events, contacts, debug snapshot, character query provider. 34 functions, 35 structs |
| `native/systems/phys/epic/include/ages/phys/math.hpp` | UE EULA (derived) | Internal maths with UE semantics (double `Real`, `Rotation3`, `RigidTransform3`, `AABB3`) |
| `…/ages/phys/geometry.hpp` | UE EULA (derived) | Collision layer: `GeomRef`, shape queries, contact points, one-shot manifold sink |
| `…/ages/phys/spatial.hpp` | UE EULA (derived) | Broadphase and scene-query structure (5.9 spatial partitions, de-virtualised) |
| `…/ages/phys/joint_settings.hpp` | UE EULA (derived) | `FPBDJointSettings` / `FPBDJointSolverSettings` field for field |
| `…/ages/phys/solver.hpp` | UE EULA (derived) | Solver body state and the constraint-container function table (internal seam) |
| `native/systems/phys/src/units.hpp` | ours (MIT) | Host units ↔ internal centimetres (§8) |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_phys_headers.sh` (gcc, clang, MinGW; C11 and C++17 for the C header with `-Wpadded -Werror`; C++17 for the internal headers) prints `AGES-PASS phys headers`. `scripts/gen_bindings.py` parses `ages_phys.h` into `com.twest.ages.physics` (35 structs, the 34-entry table) and its layout dump compiles and runs; that needs the one-line `SYSTEMS` entry in §14.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched file by file into a local copy of the source (§12).

**As built.** Where the build differs from the plan below:
- Joints: the cached (linear) Gauss-Seidel solver only; the non-linear solver is not ported (§2.4).
- The 20-box tower needs 16 substeps to stand for 10 s; a single heap in a height-field bowl sleeps after 16–20 s.
- The space-invariance test (§8.5) omits the tumbling pile and the ray/sweep batch.
- Height fields split each cell on the other diagonal from Unity terrain; the Unity binding cooks columns reversed and mirrors the shape (0.033 mm error). A native split option is open.
- The 1,000-body pile meets 60 Hz. The editor's Pile demo (a bowl that gathers the bodies into one big island) is reproduced natively by `ages_phys_bench_pile_bowl`. Before the item-95 speed work it took 12.9 ms serial and 8.7 ms on 8 threads, because the serial broadphase (one tree query per body, about 2 ms), the per-step reinsertion of every moving body (about 1.1 ms) and the per-pair shape bounds in the midphase (about 0.6 ms of 1.2) did not fan out. Now dynamic pairs come from a sort and sweep, dynamic tree leaves carry 5 cm of padding, and the midphase computes each body's bounds once per substep: 6.8 ms serial and 3.7 ms on 8 threads, with bit-identical results. The island solve then fanned out per island only, so the bowl's one big island solved on one thread. A group of 256 contacts or more is now solved across all workers in waves of contacts (section 6.2), bit-identical to the serial solve, and the sweep axis is chosen by an estimate of its candidate count instead of centre variance (variance picked the height axis while bodies rained on a dense heap). Same machine and load, 8 threads, main against the change: bowl pile 4.5-4.7 ms against 3.5-3.7 ms (solve 1.7-1.8 ms against 0.7-0.8 ms). The showcase's physics beat natively (`ages_phys_bench_showcase_drop`: boxes and spheres in waves of 100, 300 and 1,000 onto a mesh floor at 50 Hz) at 1,000 bodies: 3.4-3.7 ms against 2.7-2.9 ms; state hashes unchanged. Sleeping and contact caching (restored manifolds, saved friction anchors) were already in. In the Unity editor the pile took 12.7 ms before this work, with no gain from the job-backed `parallel_for`, and 5.5 ms after (worst step 13.2 ms), still over the 4 ms target. `ValidatePile` fails above 16.7 ms and warns above 4 ms.
- The Linux/Windows cook-hash comparison (§10.2) has not been run, so `AGES_CAP_DETERMINISTIC` stays off. No player build or run on Windows yet.

---

## 0. Decisions at a glance

1. **One system library, `phys`, plus a reusable static collision layer.** `ages_phys.so/.dll` is the hot-swappable system. Its collision layer (maths, shapes, GJK/EPA, contact manifolds, spatial partition; `epic/core/`) also builds as the static library `ages_physcore` so cloth, vehicles and destruction can link the same code without linking `phys` (systems never link each other). Both are EULA-covered.
2. **Port the 5.9 rigid core, adapt only the engine layer.** Ported as-is in structure and maths: shapes, GJK/EPA/SAT, one-shot manifolds, mesh contact generation, the collision constraint and its solver, `FPBDRigidsEvolutionGBF`'s step order, island manager (sleeping), island-group solve, 6-DOF joints, mass properties, material combine rules, the 64-channel filter. Adapted: particle SOA and handles (flat arrays on host memory, ids from our handle pool), the implicit-object class tree (tagged `GeomRef`, no virtuals), the task graph (host `parallel_for`), CVars (constants or world settings). Skipped: proxies, marshalling, game-thread/physics-thread split, rewind/resim, geometry collections, clustering, softs, CVD, debug draw, ISPC.
3. **Broadphase and queries use the 5.9 ChaosSpatialPartitions module, not `TAABBTree`.** 5.9's evolution still uses the 9.6k-line templated `TAABBTree` collection. The new experimental module (4k lines; dynamic tree, time-sliced static tree, one collection) does the same job behind a small interface. We de-virtualise it (`spatial.hpp`) and make pair order a function of ids, not tree shape. Simulation results stay the same because pairs are sorted before narrowphase.
4. **Internal scale is Unreal's (centimetres); axes stay the host's.** Every tuned 5.9 constant (cull distance 3 cm, sleep thresholds, tolerances, epsilons) keeps its meaning without editing hundreds of literals. Conversion happens once at the ABI (`units.hpp`). The few hard-coded up-axis sites become `space.up` (§8).
5. **Threading: a host `parallel_for` inside `world_step` (MAIN)**, an ABI-minor addition (exact diff in §6.3). Chaos forks and joins about 25 times per substep with counts known only at run time; staged RANGE phases would need as many ABI round trips and binding code paths. RANGE stays for scene-query batches. Every result is independent of worker count, and a serial path always exists.
6. **No Eigen, no ISPC, no third-party code in 1.0.** The rigid core never includes Eigen (only `Math/BlockSparseLinearSystem.cpp`, a soft-body solver we skip, does). MPL-2.0 code is now allowed unmodified in `third_party/`, which later soft-body work may use. ISPC kernels are skipped; their scalar C++ paths are ported.
7. **Determinism is a porting rule.** Chaos's deterministic mode is always on, and every order (bodies, pairs, islands, constraints) is a function of handle ids and pair keys, never of pointers, hash order, thread timing or tree shape. `AGES_CAP_DETERMINISTIC` is set only after the Linux/Windows blob comparison passes.
8. **Character movement can query phys inside the library.** `char_query_provider` hands out a RANGE-safe batch function whose types are layout-identical to the `move` system's `ages_move_query_fn` provider (§5.5), so movement answers its sweeps without a host round. The two headers never include each other; a ours check asserts every offset.
9. **Unity: a second physics world beside PhysX** (decision), with its own components (`AgesBody`, `Ages*Collider`, `AgesJoint`), stepped in `FixedUpdate`. PhysX is untouched. An optional one-way mirror copies PhysX static colliders into the AGES world, so AGES bodies can land on level geometry authored for PhysX.

---

## 1. Scope and milestones

| M | Content | Test |
|---|---|---|
| M1 | **Collision layer** (shared): maths, sphere/box/capsule/convex/mesh/height field, convex hull cook, mesh BVH cook, height-field cook, GJK/EPA/SAT, raycast/sweep/overlap per shape, one-shot manifolds for every pair, spatial partition | Query fuzz against brute force; manifold golden cases; cook determinism |
| M2 | **Rigid solver**: worlds, bodies, commands, integration, broadphase/midphase/narrowphase, contact solver, islands, sleeping, events, readback, state save/load, scene-query batches | A 20-box tower stays up for 10 s; a 1,000-body pile sleeps; deterministic replay; `swaptest phys` |
| M3 | **Joints and CCD**: 6-DOF joint solver (limits, soft limits, drives, projection, break, plasticity), joint events, swept CCD and MACD | Ragdoll chain, hinge door, motor; fast-bullet CCD test; hot-swap mid-simulation without a pop |
| M4 | **Unity**: package, components, assets, editor tools, sample, validators | 1,000-body scene at 60 Hz; `AGES-PASS` validators |
| later | ISPC kernels, solver partitions (5.9 experimental, off by default), partial-island sleep, character movement on physics (row 5), cloth/vehicle/destruction consumers, double-precision ABI positions, async step | — |

Out of scope: geometry collections and clustering (row 16), softs/cloth/flesh (rows 6, 33), `Character` (row 5), the proxy/marshalling layer, rewind and resimulation, the visual debugger, physics fields, level sets and ML level sets, weighted lattices, tapered capsules/cylinders and extruded capsules (UE uses them for cloth and hair).

---

## 2. Port map (UE 5.9 → AGES)

Legend as in the animation design: **PORT** (algorithm and data layout ported into `epic/`, renamed, UObject removed), **ADAPT** (ported but restructured), **OWN** (our code replaces it), **ENGINE** (Unity binding), **SKIP**. Paths are under `Engine/Source/Runtime/`; line counts are measured on the fetched files.

### 2.1 Maths and geometry (`epic/core/`, ~38k lines)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Experimental/ChaosCore/Public/Chaos/{Real,Vector,Rotation,Transform,AABB,Matrix,Pair,Core,CorePlane,CoreSegment,CoreSphere,CoreCapsule}.h`, `Private/{Rotation,Transform}.cpp`, `Private/Chaos/{AABB,CoreCapsule}.cpp` | ~6k | **ADAPT** → `math.hpp` | Chaos maths wraps UE Core `FVector`/`FQuat`/`FTransform` and SIMD `VectorRegister`. We keep the semantics (`math.hpp` header comment) in plain scalar C++ with deterministic `sqrt`/trig from `ages/core/dmath`. **Approved extra reads** for semantics: `Runtime/Core/Public/Math/{Vector,Quat,Transform,TransformNonVectorized,UnrealMathUtility,Matrix}.h` (We fetch only these). |
| `ChaosCore/Public/Chaos/{Raycasts,Sweeps,SweepsMTD}.h` + `.cpp` | ~1.3k | **PORT** | Primitive ray/sweep kernels. |
| `ChaosCore/…/{ArrayND,ArrayCollection*,HandleArray,ObjectPool,Simd4,SimdTypes,Vector16/32Int8*,ImplicitQRSVD,Matrix33.isph}` | ~9k | **SKIP** | Containers become `ages::Array`; SIMD paths later. |
| `Chaos/Public/Chaos/{Sphere,Box,Capsule,Plane,Segment,Triangle,Cylinder}.h`, `Private/Chaos/Box.cpp` | ~3k | **PORT** | `FCapsule` stays a segment + radius (axis-neutral). Cylinder is query-only for now (no Unity collider). |
| `…/{ImplicitObject,ImplicitObjectType,ImplicitFwd,ImplicitObjectScaled,ImplicitObjectTransformed,ImplicitObjectUnion}.h`, `ImplicitObject.cpp`, `ImplicitObjectUnion.cpp` | ~4.5k | **ADAPT** → `GeomRef` | Class tree, ref counting and `Visit` become a tagged struct plus `switch`; scaled wrappers become `GeomRef.scale`; union and transformed become the body's shape list with local transforms. |
| `…/{Convex,ConvexHalfEdgeStructureData,ConvexStructureData,ConvexFlattenedArrayStructureData,CollisionConvexMesh,ConvexOptimizer}.h` + `.cpp` | ~5.5k | **PORT** (cook + runtime) | Hull build (`FConvexBuilder`), face merge, vertex reduction, half-edge structure, margins. Cook output is our blob (§4.1). |
| `…/TriangleMeshImplicitObject.h/.cpp`, `TriangleMesh.h/.cpp` (adjacency parts only) | ~6k | **PORT** (cook + runtime) | BVH (`FTrimeshBVH`), 16/32-bit indices, material indices, back-face raycast flag. Build parts become cook; runtime walks the cooked BVH. |
| `…/HeightField.h/.cpp` | ~3.7k | **PORT** | Quantised heights, holes, per-cell materials, min/max BVH. Local grid X = column, Y = row, Z = height is kept internally; the cook maps the host's forward/right/up onto it (§8). |
| `…/MassProperties.h/.cpp` | ~0.6k | **PORT** | Includes the closed-form inertia diagonalisation (no Eigen). |
| `…/{GJK,GJKShape,EPA,SAT,Simplex,CastingUtilities}.h` | ~5k | **PORT** (scalar paths) | `EPAVectorized`, `SimplexVectorized`, `AABBVectorized`, `OBBVectorized` are **SKIP** in 1.0 (SSE4/AVX helpers; scalar versions exist and keep SSE2 determinism). |
| `…/GeometryQueries.h/.cpp` | ~1k | **PORT** | `OverlapQuery`, `SweepQuery` dispatch → `geom_overlap`, `geom_sweep`. |
| `Private/Chaos/CollisionOneShotManifolds{,MeshShapes,MiscShapes}.cpp/.h`, `CollisionResolution.cpp`, `CollisionResolutionUtil.cpp` | ~6k | **ADAPT** | Pair dispatch and every one-shot manifold builder. Output goes to `ManifoldSink` instead of the constraint. |
| `Private/Chaos/Collision/{CapsuleConvexContactPoint,CapsuleTriangleContactPoint,ContactPointsMiscShapes,ContactTriangles,ConvexTriangleContactPoint,MeshContactGenerator,SphereConvexContactPoint,SphereTriangleContactPoint,TriangleOverlap,GJKContactPointSwept}.cpp` + headers | ~6.5k | **PORT** | Contact points per pair, mesh contact generation with edge pruning and smooth edges, swept contacts for CCD. |
| `Experimental/ChaosSpatialPartitions/**` (Public, Private) | 4.1k | **ADAPT** → `spatial.hpp` | Virtual `ISpatialPartition` → one concrete class; visitors → function pointers; `collect_pairs` added with id-ordered output. |
| `Chaos/Public/Chaos/{AABBTree,AABBTreeDirtyGridUtils,BoundingVolume*,ISpatialAcceleration*,SpatialAccelerationCollection}.h` | 9.6k | **SKIP** (read for broadphase semantics) | Replaced by the spatial partition (decision 3). |
| `…/{Levelset,MLLevelset*,WeightedLatticeImplicitObject,TaperedCapsule,TaperedCylinder,ExtrudedTaperedCapsule,Tetrahedron,SkinnedTriangleMesh}` | — | **SKIP** | Not rigid-body shapes we expose. |

### 2.2 Collision detection and contact solve (`epic/solver/`, ~16k lines)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Chaos/Private/Chaos/Collision/SpatialAccelerationBroadPhase.h`, `ParticlePairMidPhase.cpp/.h`, `CollisionDetector`, `CollisionContext.h`, `CollisionKeys.h`, `CollisionFilter.h` | ~4.5k | **ADAPT** | Broadphase now calls `SpatialPartition::collect_pairs`; midphase keeps the per-particle-pair shape-pair list, bounds tests, cull distance, MACD expansion, manifold restore. `ParticlePairBroadPhaseFilter` is ported unchanged (§4.5). |
| `…/Collision/PBDCollisionConstraint.cpp/.h`, `PBDCollisionConstraintHandle`, `CollisionConstraintAllocator`, `CollisionConstraintFlags`, `CollisionPruning` | ~6k | **ADAPT** | Constraint with manifold points, saved points (static friction anchors), accumulated impulse, GJK warm-start, restore rules. Allocator pools on host memory; expiry by epoch as in 5.9. |
| `…/Collision/PBDCollisionSolver.cpp/.h`, `PBDCollisionContainerSolver.cpp/.h`, `SolverCollisionContainer`, `PBDCollisionSolverSettings.h`, `PBDCollisionSolverUtilities.h`, `PBDCollisionConstraints.cpp/.h` | ~5k | **PORT** | The default (Gauss-Seidel, non-SIMD) collision solver: position phase with static friction, velocity phase with restitution, shock propagation, max push-out. `…Jacobi` and `…Simd` variants and `.ispc` are **SKIP** (not default). |
| `Private/Chaos/CCDUtilities.cpp`, `CCDUtilities.h` | ~1.5k | **PORT** | Swept CCD (`FCCDManager::ApplyCCD`, `ProjectCCD`). MACD lives in the midphase. |
| `ContactModification`, `MidPhaseModification`, `CCDModification` callbacks | — | **SKIP** (1.0) | Would need callbacks into the host during a step. A later API could expose a command-buffer form. |
| `…/Collision/SimRaycast`, `SimSweep`, `BasicBroadPhase`, `ParticlePairBroadPhase`, `ParticleCollisions` | ~1.5k | **SKIP** | Alternatives to what we keep. |

### 2.3 Evolution, bodies, islands (`epic/solver/`, ~21k lines, about half replaced)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Private/Chaos/PBDRigidsEvolutionGBF.cpp`, `PBDRigidsEvolution.cpp`, headers | ~4k | **ADAPT** | `AdvanceOneTimeStepImpl` order kept exactly (§5.4). `Integrate`, `ApplyKinematicTargets`, gravity, ether drag, max velocities, gyroscopic torque, inertia conditioning, `ParticleUpdatePosition`. Callbacks, resim caches, CVD, clustering calls are removed. |
| `Public/Chaos/{PBDRigidsSOAs,ParticleHandle,RigidParticles,GeometryParticles,KinematicGeometryParticles,PBDRigidParticles,ParticleIterator,ParticleDirtyFlags,KinematicTargets}.h` | ~6k (+3k cpp) | **OWN** (semantics read) | Replaced by flat SOA arrays indexed by our handle slots, with views (active dynamic, moving kinematic, static) rebuilt in id order. No templates, no handle pointers across files. Particle *fields* and their update rules are kept (X, R, V, W, P, Q, PreV, PreW, VSmooth, WSmooth, CoM, RoM, InvM, InvI, sleep state, CCD flags, collision group, kinematic target). |
| `Public/Chaos/Evolution/{SolverBody,SolverBodyContainer,ConstraintGroupSolver,SolverConstraintContainer,IterationSettings,IndexedConstraintContainer}.h` + `.cpp` | ~3k | **ADAPT** | Solver body gather/scatter; virtual container solver → `ConstraintContainerOps` (`solver.hpp`). |
| `Public/Chaos/Island/*.h`, `Private/Chaos/Island/*.cpp` | ~6k | **PORT** | Island graph (persistent nodes and edges, merge/split), sleep and wake (`ProcessIslandSleep`, isolated particles, momentum propagation, sleep counters), levels for shock propagation, island groups. Partial-island sleep (experimental) is **later**. |
| `Evolution/SolverPartitionManager.*` | ~1k | **SKIP** (later) | 5.9 experimental, off by default (`p.Chaos.Solver.PartitionManager.Partitioning = 0`). |
| `Evolution/PBDMinEvolution.*` | ~1.2k | **SKIP** | The RBAN mini-solver (physics-driven animation, row 17, may use it later). |
| `TaskDispatcherEvolution.h`, `Private/TaskDispatcherSolver.*` | ~1k | **ADAPT** | UE task launches become `host->parallel_for` ranges (§6). The dependency chain collapses into the serial step order. |

### 2.4 Joints (`epic/joint/`, ~14.5k lines)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Public/Chaos/PBDJointConstraintTypes.h`, `PBDJointConstraintData.*` | ~0.6k | **PORT** → `joint_settings.hpp` | Settings field for field; `Sanitize`. |
| `Private/Chaos/PBDJointConstraints.cpp/.h`, `PBDJointConstraintUtilities.*`, `JointProperties.inl` | ~4k | **ADAPT** | Container, break and plasticity rules, violation thresholds, teleport/projection, contact transfer scale. |
| `Private/Chaos/Joint/{PBDJointCachedSolverGaussSeidel,PBDJointSolverGaussSeidel,JointSolverConstraints,PBDJointContainerSolver,ColoringGraph}.cpp` + headers, `JointConstraintsCVars` | ~9k | **PORT** | Cached Gauss-Seidel solver (the default "linear" solver), drives (SLerp, twist/swing, linear), soft limits, mass conditioning, shock propagation. `.ispc` is **SKIP**. CVars become `JointSolverSettings` defaults. As built: the non-linear solver is **not ported**, so the linear-solver flag has no effect (SOURCES.md). |

### 2.5 Materials, filtering, settings

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Chaos/Public/Chaos/PhysicalMaterials.h/.cpp`, `Defines.h` (`FChaosPhysicsMaterial`) | **PORT** | Fields, defaults and combine rules (`CombineHelper`, `ChooseCombineMode`). Strength, damage modifiers and soft-collision mode (destruction, experimental) are **SKIP**. |
| `Chaos/Public/Chaos/CollisionFilterData.h/.cpp` | **ADAPT** | 64-channel model (`FShapeFilterData::NarrowFilter`, block/overlap masks, mask filter), stored unpacked (`ages_phys_filter`) instead of four packed words. |
| `PhysicsCore/Public/{BodySetupEnums,BodyInstanceCore,PhysicsSettingsCore,PhysicsSettingsEnums}.h`, `Chaos/ChaosConstraintSettings.*` | read for defaults | Iteration counts (8/1/1), sleep defaults, collision trace flags. |
| `PhysicsCore` scene and query glue (`ChaosScene`, `SQAccelerator`, `SQVisitor`, `ChaosEngineInterface`) | read for query semantics | Multi-trace rule (touches before the first block), filter callbacks. Code is UObject-bound: **OWN** query front end in `src/query.cpp` over `spatial.hpp` + `geom_*`. |
| `Experimental/RigidPhysics/**` (72 files) | read only | Epic's new thin 5.9 API: confirms our shape set, the 6-DOF surface and the scene/body/shape split. No code taken. |

### 2.6 Our own code (`src/`, MIT)

Plugin descriptor and table, ABI validation and unit conversion (`units.hpp`), handle pools, geometry/material registries, blob formats and validation, state save/load, events, the query front end, debug snapshot, statistics, the `parallel_for` adapter.

---

## 3. Libraries and folders

```
native/systems/phys/
  include/ages/ages_phys.h          public C API (ours)
  CMakeLists.txt                    ages_add_system(phys …) + add_library(ages_physcore STATIC epic/core/**)
  src/                              ours: plugin.cpp api.cpp units.hpp registry.cpp world.cpp bodies.cpp
                                    state.cpp events.cpp debug.cpp parallel.hpp world.hpp (internal seam)
                                    query.hpp/.cpp, char_query.cpp, joints_api.hpp/.cpp
  epic/include/ages/phys/           derived internal contracts (ours): math geometry spatial joint_settings solver
  epic/core/                        ages_physcore: math/ shapes/ convex/ mesh/ heightfield/ gjk/
                                    queries/ contacts/ spatial/ cook/
  epic/solver/                      particles evolution collision/ island/ ccd glue
  epic/joint/                       joint container, solvers, utilities
  epic/ccd/                         swept CCD (CCDUtilities)
  tests/                            ctest sources (each track its own files)
native/hosts/cli/scenarios_phys.c   joint scenes added with the joint solver
native/tests/headers/               ours: check_phys_headers.sh, phys_headers_check.c, phys_epic_headers_check.cpp
Packages/com.twest.ages.physics/
```

- `ages_add_system(phys …)` compiles everything under `epic/**` into the plugin. `ages_physcore` compiles `epic/core/**` a second time as a `-fPIC` static library for other systems; cloth, vehicle and destruction add `target_link_libraries(ages_<sys>_obj PUBLIC ages_physcore)` and `target_include_directories(… PRIVATE ${AGES_NATIVE_DIR}/systems/phys/epic/include)`. `epic/core` must not include anything from `epic/solver`, `epic/joint` or `src`.
- Internal namespace `ages::phys`. Ported classes are renamed (`FPBDRigidsEvolutionGBF` → `ages::phys::Evolution`, `FPBDCollisionConstraint` → `CollisionConstraint`, `FPBDIslandManager` → `IslandManager`, `FConvex` → `Convex`); no `F`/`T`/`U` prefixes.
- Native rules from the animation tracks apply: C++17, no exceptions, no RTTI, **no virtual functions**, no `std::` containers or `<functional>`, no `thread_local`, no static constructors, no libstdc++ link dependency (`readelf -d` NEEDED = libc, libm), all memory through the host allocator. Templates are fine when header-only.
- `src/` may include `epic/include` headers (allowed for a system's own glue). Tests may too.

---

## 4. Data model

### 4.1 Geometry assets (cooked blobs)

- **Cook** (ANY thread): `convex_cook`, `mesh_cook`, `heightfield_cook` take host arrays and write a blob through `ages_writer`. Same input → same bytes (no pointers, no timestamps, deterministic hull and BVH builds, `parallel_for` splits must not change output).
- **Blob** = header (magic `PGEO`, kind, cook version, payload size, FNV-1a-64 content hash, internal scale flag `cm`) + 16-byte-aligned sections addressed by offset. Contents per kind:
  - Convex `PCVX`: planes, vertices, half-edge structure (`FConvexStructureData`, 8- or 16-bit index variants), margin, local bounds, volume, CoM, inertia (at density 1).
  - Mesh `PMSH`: vertices, triangles (16-bit when < 65,536 vertices), BVH nodes and leaves, per-triangle material indices, flags (back-face rays).
  - Height field `PHFD`: rows, cols, height quantisation (min, scale, uint16 heights as 5.9), per-cell material indices with holes, scale, min/max BVH, the host-frame mapping (§8).
- **Register** (MAIN): `geometry_register(id, blob, size, flags)`, host-chosen nonzero ids. Validation checks every offset, count, index and the hash (untrusted input; fuzzed). With `AGES_PHYS_REG_RETAIN` the library keeps a pointer to host memory (Unity: a pinned persistent `NativeArray`); otherwise it copies.
- **Cook version** is per kind. A newer library that no longer accepts a blob returns `AGES_ERR_VERSION` from `geometry_register`, so a hot-swap rolls back and the editor re-cooks (as in animation §7).
- Primitives (sphere, box, capsule) are never assets: their parameters sit in the shape desc.

### 4.2 Materials

`material_set(id, ages_phys_material)` per context; id 0 is the built-in default (5.9 `FChaosPhysicsMaterial` defaults: friction 0.5, static 0, restitution 0.1, density 1000 kg/m³ = UE's 1 g/cm³). Combine rules are 5.9's: average/min/multiply/max with the larger mode winning. `surface_type` is the host's surface id (UE's `SurfaceType`), used for footstep-style lookups and returned by character queries. Materials are host assets like geometry (re-registered after a swap), not state. Mesh and height-field shapes carry a material id list indexed by the cooked per-face material index.

### 4.3 Bodies and shapes

- A body is a particle in 5.9 terms: static, kinematic or dynamic, with up to 256 shapes. Each shape has its own local transform, scale, geometry, material(s), filter, flags and user value. Shape indices are stable for the body's life (`body_set_shapes` replaces all of them).
- Mass properties come from the shapes (`MassProperties` per shape at the material's density, combined and diagonalised as 5.9 does), unless `EXPLICIT_MASS` / `EXPLICIT_INERTIA` / `EXPLICIT_COM` override them. `SET_MASS` rescales inertia like UE's mass override.
- Mesh and height-field shapes are allowed on static and kinematic bodies only (5.9 doesn't simulate dynamic trimeshes well; the error is `AGES_ERR_INVALID_ARG`).
- Commands (`bodies_apply`) change state between steps: forces and torques accumulate for the next step only (5.9 external force semantics); impulses are applied as velocity changes at the start of the next step; `SET_TRANSFORM` teleports and resets that body's collision manifolds; `SET_KINEMATIC_TARGET` makes the kinematic reach the target at the end of the next step (velocity derived from the delta, interpolated across substeps as `ApplyKinematicTargets` does).

### 4.4 Joints

`ages_phys_joint_desc` is `FPBDJointSettings` field for field (bools packed into `flags`, enums as `int32`), plus the two bodies. body0 is the child and body1 the parent, as in 5.9's `[child, parent]` connector order; a null body1 attaches to the world. Breaking produces `JOINT_BROKEN` and leaves the joint in place but disabled (state `BROKEN`), as 5.9 does; `joint_destroy` removes it. `joints_set_targets` is the batched hot path for drive targets (ragdolls, motors).

### 4.5 Filtering

The 5.9 rule, applied in this order for a simulation pair: same body → no; either disabled → no; both non-dynamic → no; collision groups (0 = all, −1 = none, otherwise equal or 0); ignored pair (`collision_ignore`, joint with collision off) → no; then per shape pair: both `SIM`, `NarrowFilter` (each blocks the other's channel). Probe shapes use block-or-overlap and never generate a response; they produce `PROBE_BEGIN/END`. Queries: §5.3.

### 4.6 Worlds

Up to 16 worlds per context (one per Unity scene, plus editor previews). A world owns bodies, joints, the spatial partition, collision constraints, islands, event queue and stats. Worlds never interact.

---

## 5. The C ABI

ARCHITECTURE §2–§4 and the existing pattern: one exported `ages_plugin_get`, an `ages_phys_api` table starting with `size, version`, handles from `AGES_DEFINE_HANDLE`, MAIN/READ/RANGE/ANY markings, append-only structs with `size, version`. Hot-path array elements (shape descs, commands, states, queries, hits, events, contacts, targets) carry no header and are versioned by the API minor. The only RANGE entry (`query_range`) takes the context, one **const pointer** to a batch struct and two `uint32_t` (BC1064).

Capabilities: `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT | AGES_CAP_HOST_PARALLEL` (the last is new, §6.3). `AGES_CAP_DETERMINISTIC` only after the cross-OS test (§10.2). `query()` keys: `max_worlds`, `max_bodies`, `max_joints`, `max_shapes_per_body`, `max_substeps`, `cook_version_convex`, `cook_version_mesh`, `cook_version_heightfield`, `internal_units_per_meter` (100).

### 5.1 Functions (34)

| Group | Functions | Thread |
|---|---|---|
| Cook | `convex_cook`, `mesh_cook`, `heightfield_cook` | ANY |
| Assets | `geometry_register`, `geometry_unregister`, `material_set`, `material_remove` | MAIN |
| Asset queries | `geometry_info`, `geometry_triangles` | READ |
| World | `world_create`, `world_destroy`, `world_set_desc`, `world_shift_origin`, `world_step` | MAIN |
| | `world_stats` | READ |
| Bodies | `bodies_create`, `bodies_destroy`, `body_set_shapes`, `body_set_shape_filter`, `bodies_apply`, `collision_ignore` | MAIN |
| | `bodies_get_state`, `world_get_moved`, `body_info` | READ |
| Joints | `joint_create`, `joint_destroy`, `joint_set`, `joints_set_targets` | MAIN |
| | `joints_get_state` | READ |
| Queries | `query_range` | RANGE |
| | `char_query_provider` (hands out a RANGE-safe function, §5.5) | MAIN |
| Events | `events_drain` | MAIN |
| | `contacts_get`, `debug_snapshot` | READ |

### 5.2 Validation

Every entry validates sizes and versions of structs (`size` ≥ the fields it reads), handle generations, finite floats (NaN/inf → `AGES_ERR_INVALID_ARG`), unit quaternions (renormalised if within 1e-3, else rejected), counts against limits, and shape/geometry compatibility. Batch calls apply valid items and return the first error. Nothing a host passes can crash the library.

### 5.3 Queries

`query_range(batch, begin, end)` runs queries of three kinds (ray, sweep, overlap) with geometry sphere/box/capsule/convex, against the world's spatial partition through `geom_raycast/geom_sweep/geom_overlap`. Filter modes: **channel** (a shape blocks if its block mask has the query channel, touches if its overlap mask has it; UE trace channels) and **objects** (shapes whose channel bit is in `object_mask` block; UE object queries). Result modes: closest blocking hit (default), `MULTI` (UE multi-trace: every touch before the closest block, then the block), `ANY` (early out). Hits are sorted by distance, then body id, then shape index, so results never depend on tree shape. Each query writes into its own slice of the hit array: safe in parallel jobs. Queries read the world as it was at the end of the last step plus MAIN changes since (bodies created, teleported); they never see a step in progress (MAIN and RANGE never overlap).

### 5.4 Step order (per substep, 5.9 `AdvanceOneTimeStepImpl`)

1. Apply queued commands (first substep only) and kinematic targets (interpolated by substep fraction).
2. Integrate dynamic bodies: gravity, external forces, ether drag, max speeds, gyroscopic torque; predict P, Q. **(fan-out)**
3. Update spatial partition bounds (with velocity expansion as 5.9 `ComputeIntermediateSpatialAcceleration`). **(fan-out for bounds)**
4. Broadphase: `collect_pairs` → filtered body pairs, sorted. Midphase per pair: shape pairs, bounds tests, MACD. **(fan-out over pairs)**
5. Narrowphase: manifolds via `generate_manifold`, restore or rebuild, saved points. **(fan-out over pairs)**
6. Joint collision transfer; inertia conditioning; swept CCD (`ApplyCCD`).
7. Island graph update (add/remove constraints), island merge/split, prune expired collisions.
8. Island groups: gather bodies and constraints, solve position iterations, velocity iterations, projection iterations, scatter (collisions then joints, in the 5.9 container order). **(fan-out per group; a group of 256 contacts or more fans out inside itself, in waves)**
9. CCD projection; sleep and wake (island and isolated particles); update positions (X ← P, R ← Q, velocities from deltas); joint breaks and plasticity.
10. Events: contact begin/end from constraint lifetimes, probe begin/end, joint broken/violation, sleep/wake. Moved list for `world_get_moved`.

Per frame the host does: `bodies_apply` + `joints_set_targets` (MAIN) → `world_step` (MAIN, fans out) → `world_get_moved` (READ) → `events_drain` (MAIN) → write engine transforms; queries any time between steps.

### 5.5 Character query provider (for `move`)

The movement system (`docs/systems/move/DESIGN.md` §5.3, `ages_move.h`) answers its collision queries through the host in rounds, or in-library through an optional provider `ages_move_query_fn`. Phys supplies that provider:

- `char_query_provider(ctx, world, config, out)` (MAIN) returns `{user, query}` for one world. `ages_phys_char_query`, `_hit`, `_query_result`, `_fn` and `_provider` are layout-identical to `ages_move_query`, `_hit`, `_query_result`, `ages_move_query_fn` and `ages_move_query_provider`, and the kind, flag and result constants have the same values. The host passes the pair to move's `world_set_query_provider` unchanged. `native/tests/headers/phys_move_compat_check.c` asserts every offset, size and constant whenever the move header is in the tree.
- Semantics are move's: sweeps return every initial overlap (time 0, normal and depth from the MTD), then the first blocking hit, at most 4, sorted by time, depth, body id and shape index; LINE returns the closest block; OVERLAP sets `OVERLAP_BLOCKED`. Blocking uses the trace-channel rule with `query.channel`. `surface` comes from the new material field `surface_type`; `NO_STEP_UP` and `SLOPE_OVERRIDE` come from new shape flags plus the shape's `walkable_slope_cos`. `body` is the hit body's user value for kinematic and dynamic bodies; `HIT_DYNAMIC_BODY` is set with `AGES_PHYS_CQ_MOVING_BASES`, and the host then writes those bodies' poses to move. `AGES_PHYS_CQ_IGNORE_SELF` skips bodies whose user value equals `query.user`, so a character's own kinematic proxy body is never hit. NAV_PROJECT is answered only with `AGES_PHYS_CQ_NAV_FROM_GEOMETRY` (a ray along −up onto blocking geometry); real navmesh projection stays with the host or a later nav system.
- Implementation is a thin adapter over the same front end as `query_range`: build the capsule (axis = rotated `space.up`) or box, convert units, run `geom_sweep`/`geom_overlap` with MTD through `spatial.hpp`, sort and fill. No allocation, no host calls; bounded stack scratch only, like every RANGE query (no worker index exists in RANGE).
- Threading and lifetime: any number of move `step_range` workers may call it at once. The host never runs a move tick during a phys MAIN call on the same context (Unity: move ticks before the AGES world step in `FixedUpdate`; the CLI is single-threaded). The function lives in the phys image: before a phys hot-swap or unload, and before `world_destroy`, the host detaches it from move; afterwards it calls `char_query_provider` again and re-attaches. The provider is not state; its config is the host's.
- Same space and units: both systems get the host's `ages_space`, so query positions arrive in host units and phys converts them as it does every input.

---

## 6. Threading

### 6.1 Why not staged RANGE phases

Chaos 5.9 runs these parallel loops inside one substep (fetched code): integration batches (`FTaskDispatcherEvolution::DispatchIntegrate`), kinematic target batches, spatial pending-data pruning, broadphase per particle, narrowphase per midphase, constraint allocator pool warm-up, island-group gather bodies / gather constraints / solve groups / scatter constraints / scatter bodies (`FPBDIslandGroupManager::SolveParallelFor`, five `PhysicsParallelFor`s), collision container prepare/filter/sort/setup (six in `PBDCollisionContainerSolver.cpp`), solver body container reads, CCD. That is about 25 fork/join points per substep, and the number of items in each is known only after the previous phase. A staged API would need a phase descriptor query, a RANGE call and a host wait for each of them, with substeps multiplying that. Unity would end up scheduling and completing 25+ jobs per substep anyway (exactly what a host `parallel_for` does), but through a much larger ABI and binding. Godot (`WorkerThreadPool.add_group_task` + wait) is the same.

### 6.2 The rule

- `world_step` (MAIN) may call `host->parallel_for(count, grain, fn, user)` **only** when the host sets `AGES_HOST_FLAG_FRAME_PARALLEL` and the world is not `AGES_PHYS_WORLD_SERIAL`. Otherwise it runs every range inline (`count` ranges on the calling thread, worker index 0).
- Callbacks run library code only: they never call host services except `mem_alloc`-free reads and profiler zones, never call back into the engine, and never call `parallel_for` (no nesting).
- **Results never depend on the split or the worker count.** Each range writes only its own items; reductions are done after the join in index order; per-worker scratch is indexed by `worker_index` and never affects output order. Island groups all use the world's single iteration setting (5.9 merges per-group iterations with `max`; we never set per-body iterations, so grouping cannot change results). Tests compare serial and 8-thread runs bit for bit (§10).
- One island group of 256 contacts or more is solved across all workers (`solve_group_wide`, `epic/solver/solve.cpp`). Each contact gets the wave 1 + the latest wave of its dynamic bodies, in island order, so every body still meets its contacts in the serial order and every contact computes from the same body state: the result is bit-identical to the serial solve. Contacts of one wave share no dynamic body and run in parallel; joints run whole between waves, where the serial solve runs them. The group runs inside one `parallel_for` whose lanes claim chunks of the current phase from counters; a phase starts when every chunk of the one before is done, so a lane waits only on chunks another lane is running, and lanes the host runs one after another cannot deadlock.
- RANGE (`query_range`) and READ calls never fan out.
- No allocation inside callbacks: per-worker scratch (`worker_count()` arenas) and per-step arrays are sized on the calling thread before the fan-out.

### 6.3 ABI addition (exact diff)

```diff
--- a/native/include/ages/ages_abi.h
+++ b/native/include/ages/ages_abi.h
@@
 #define AGES_ABI_MAJOR 1u /* descriptor / host API / loader contract; bump = incompatible */
-#define AGES_ABI_MINOR 0u /* appended fields or functions only */
+#define AGES_ABI_MINOR 1u /* appended fields or functions only */
@@
-    /* Optional fan-out for offline/editor work. May run serially on the calling
-     * thread. Per-frame work does not use this: the host schedules the library's
-     * batch entry points itself (docs/ARCHITECTURE.md section 4). */
+    /* Fan-out: runs fn over [0, count) in ranges of about `grain`, possibly on
+     * several threads, and returns only when every range has finished. May run
+     * serially on the calling thread.
+     * - Offline/editor work (cooks, bakes) may always use it.
+     * - Inside MAIN calls (per-frame work) only a library with
+     *   AGES_CAP_HOST_PARALLEL uses it, and only when `flags` has
+     *   AGES_HOST_FLAG_FRAME_PARALLEL. RANGE and READ calls never use it.
+     * - Never nested: fn must not call parallel_for. fn never calls into the engine.
+     * - Library results must not depend on how ranges are split or on worker_count().
+     * - worker_index < worker_count(); ranges with the same worker_index never overlap in time. */
     void     (AGES_CALL *parallel_for)(void* user, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user);
@@
     void     (AGES_CALL *profile_end)(void* user);                     /* optional (may be null) */
+    /* Host API version 2: */
+    uint32_t flags;                   /* AGES_HOST_FLAG_* */
+    uint32_t _pad0;
 } ages_host_api;
-#define AGES_HOST_API_VERSION 1u
-AGES_ASSERT_SIZE(ages_host_api, 104);
+#define AGES_HOST_API_VERSION 2u
+/* parallel_for is a real per-frame fan-out (e.g. engine jobs) and may be used inside MAIN calls. */
+#define AGES_HOST_FLAG_FRAME_PARALLEL 1u
+AGES_ASSERT_SIZE(ages_host_api, 112);
--- a/native/include/ages/ages_plugin.h
+++ b/native/include/ages/ages_plugin.h
@@
 #define AGES_CAP_DEBUG_SNAPSHOT (1ull << 3) /* has a debug snapshot entry point */
+#define AGES_CAP_HOST_PARALLEL  (1ull << 4) /* MAIN calls may fan out through host->parallel_for (ages_abi.h) */
```

Reasons and compatibility:
- **Why the flag:** the loader's default `parallel_for` is serial (fine), but a host might implement it by starting threads per call or by queuing to a slow pool (fine for a 2-second cook, ruinous at 25 calls per substep). The flag lets a host say "this is cheap enough per frame". Without it the library must guess.
- **Why the CAP bit:** the binding knows which libraries will occupy worker threads during a MAIN call, so it can avoid scheduling a MAIN call from inside a job (Unity cannot schedule jobs from a job) and can account for the time in its profiler.
- **Compatibility:** appended field, minor bump, no layout change before `flags`. Libraries read `flags` only when `host->size >= 112`; an old host (size 104) means no frame fan-out. The loader copies `flags` through in its per-image wrapper (`native/loader/src/host.cpp`, `account_*`): a 2-line change in the binding core. `gen_bindings.py` picks the field up automatically.
- **Unity binding** (`com.twest.ages`, the Unity binding core): `parallel_for` = a Burst-compiled (or plain, per spike 0) `IJobParallelFor` over `ceil(count / grain)` batches that calls `fn` through an unmanaged function pointer with `JobsUtility.ThreadIndex` as `worker_index`, then `Schedule().Complete()` on the calling (main) thread; `worker_count` = `JobsUtility.ThreadIndexCount`; flag set. If the caller is not the main thread, run serially (no nested scheduling).
- **Rejected alternative:** a per-call `parallel_for` argument on `world_step` (no ABI change). It works, but every system that later needs fan-out (destruction, cloth, flesh) would repeat it, and the loader's per-image accounting would be bypassed.

The diff landed on main as host API version 2: `com.twest.ages` sets the flag and a job-backed `parallel_for` (`HostParallel.cs`), and `ages_host_cli --workers N` runs a thread pool. `world_step` reaches it through one helper (`src/parallel.hpp`) that keeps the flag check; with an old host it simply runs serially.

---

## 7. Hot-swap and state

Swap sequence (ARCHITECTURE §3): the new image initialises → the host re-registers every geometry blob and material under the same ids (step 4) → `state_load` of the old image's `state_save` blob → handles stay valid → the next `world_step` continues as if nothing happened.

| Chunk | Required | Saved |
|---|---|---|
| `PWLD` | yes | per world: handle id, desc (internal units), gravity, step counter, moved list of the last step |
| `PBDY` | yes | per body, in id order: handle id, world, type, flags, shapes (local transform, scale, geom kind and params, geometry id, material id and face material list, filter, flags, user), explicit mass overrides, computed mass properties, X, R, V, W, PreV, PreW, VSmooth, WSmooth, kinematic target and mode, pending forces/torques/impulses, sleep state and particle sleep counter, disabled, collision group, damping, max speeds, user |
| `PJNT` | yes | per joint: handle id, bodies, `JointSettings` (internal units), state (broken/disabled), plasticity reference distance, drive targets, last impulses, user |
| `PIGN` | yes | ignored body pairs, sorted |
| `PISL` | yes | island persistence: per island, its sleep and disable counters and flags, keyed by its lowest body id (§7.1) |
| `PCOL` | no | per collision constraint, sorted by key (body ids, shape indices, mesh feature): flags, manifold points, saved manifold points (static friction anchors), accumulated impulse, GJK warm-start simplex, last-detection shape transforms (for manifold restore), cull distance |
| `PEVT` | yes | undrained events; the set of currently touching notify pairs and probe overlaps (so begin/end never repeat or vanish) |

- **Not saved:** character query providers (§5.5; the host re-fetches them), the spatial partition (rebuilt from body bounds on load; pair order doesn't depend on it), solver bodies, island groups, per-worker scratch, geometry and materials (host assets).
- `PCOL` is optional so a future build that changes the constraint layout can skip it: the world then re-detects contacts on the next step (a tiny friction-anchor change, never a teleport). Everything else is needed for bit-identical continuation.
- Round trips: save → load into a fresh context → save is byte-identical; continue-after-swap equals the unswapped run bit for bit (`swaptest phys`).

### 7.1 Order reconstruction

A loaded world must solve in the same order as the saved one. So every container order is a pure function of ids: the body arrays and their views are kept in handle-id order; island membership and island order are recomputed from the graph in a canonical order (islands by lowest body id; bodies and constraints within an island by id and key), which 5.9's determinism pass (`FPBDIslandManager::ApplyDeterminism`, `SetIsDeterministic(true)`) already approaches. If we find a place where 5.9's incremental island merge/split order can't be canonicalised without changing results, `PISL` grows to hold the island graph's node and edge order instead; the `swaptest` acceptance line decides.

---

## 8. Axes and units

1. **Scale:** the solver works in centimetres (UE's scale) with doubles. `units.hpp` converts at the ABI: k = 100 × `meters_per_unit`. Lengths, positions, velocities, accelerations, forces and linear impulses × k; torques, angular impulses, inertias and force-mode angular stiffness × k²; densities from kg/m³ to kg/cm³. Mass, time and angles are unchanged. The full table is in `units.hpp`. Nothing under `epic/` converts units, and no tuned 5.9 constant is edited.
2. **Axes:** the internal frame is the host's frame (only scaled), so rotation and cross-product maths, frame-local joint axes and capsule segments need nothing. The hard-coded up-axis sites found in the ported set are:
   - `PBDCollisionConstraint.cpp` `CalculateWorldContactNormal` fallback `(0,0,1)` → `space.up`;
   - shock-propagation ordering default gravity `(0,0,-1) × 980` when gravity is zero → `-space.up × 980` (internal cm);
   - the default gravity of a world → `-space.up × 981 cm/s²` (9.81 m/s²);
   - `PBDJointConstraintUtilities.cpp` axis literals `(1,0,0)/(0,1,0)/(0,0,1)` are joint-frame axes: keep, mark `// AGES-AXIS-OK: joint frame`;
   - height-field grid (local X = column, Y = row, Z = height) is a shape-local convention: the cook stores the mapping rows → `space.forward`, columns → `space.right`, height → `space.up` as a fixed local rotation; when (right, forward, up) is a left-handed basis (`dot(right, cross(forward, up)) < 0`, as in Unity and UE) columns map to `-space.right` and the column order is mirrored at cook time, so the mapping is a proper rotation and triangles keep their facing. Right-handed hosts (Godot) are not mirrored.
3. **Winding:** a triangle's front face is `cross(b − a, c − a)` with the plain formula (5.9 `FTriangle::GetNormal`); back faces generate no contacts (5.9 `bCullBackFaces`). Unity's winding already matches; hosts whose winding is opposite cook with `AGES_PHYS_COOK_FLIP_WINDING`.
4. **Grep gate:** `scripts/check_phys_axes.sh` fails on literal axis vectors or `.Z`/`.z`-as-height patterns in `native/systems/phys/epic/**` without `// AGES-AXIS-OK: <reason>`, and on any use of `units`/`meters_per_unit` under `epic/`.
5. **Space-invariance test** (`tests/space_invariance.cpp`): the same scene (as built: a stack, one body of each shape, a thrown ball and a pendulum joint; a tumbling pile and the ray/sweep batch are left out, because a pile amplifies the last bit of unit conversion past any fixed tolerance) runs in UE-like (Z-up LH, cm), Unity-like (Y-up LH, m) and Godot-like (Y-up RH, m) spaces; inputs mapped by the basis change and scale, outputs mapped back, must agree within 1e-4 relative after 120 steps (float ABI rounding aside, the internal maths is identical).

---

## 9. Unity binding (`com.twest.ages.physics`, namespace `Ages.Physics`)

The package depends on `com.twest.ages`. It loads an EULA-covered binary, so it carries the §1a notices and `LICENSE-UnrealEngine-EULA.md`. The C# is ours and is published as source (EULA §4). No C# is ported, so no `EpicDerived/` folder. Menus live under `Tools/AGES/Physics/…`. Component names never say Chaos or PhysX; inspector headers say "AGES Physics (second physics world)" so nobody mistakes them for Unity's.

### 9.1 Components

| Component | Role |
|---|---|
| `AgesPhysicsWorld` | One per scene. Owns the world handle, steps in a PlayerLoop entry inside `FixedUpdate` (after `FixedUpdate.ScriptRunBehaviourFixedUpdate`, so user forces from `FixedUpdate` apply this step), uses `Time.fixedDeltaTime` and its own substep count. Gravity (default: Unity's `Physics.gravity`), iterations, depenetration speed, sleep on/off, serial toggle. Applies queued commands, steps, reads `world_get_moved`, writes transforms through a `TransformAccessArray` job, drains events to C# events. Render interpolation (off / interpolate / extrapolate) per body, binding-side, like Rigidbody. |
| `AgesBody` | Static / kinematic / dynamic; mass (auto from density or explicit), CoM override, damping, max speeds, CCD / MACD, start asleep, never sleep, collision group, gravity on/off. C# API mirrors Rigidbody where sensible: `AddForce(…, ForceMode)`, `AddTorque`, `AddForceAtPosition`, `linearVelocity`, `angularVelocity`, `MovePosition/MoveRotation` (kinematic targets), `Sleep/WakeUp`, `IsSleeping`. Commands are batched per world per step. |
| `AgesBoxCollider`, `AgesSphereCollider`, `AgesCapsuleCollider`, `AgesConvexCollider` (Mesh → cooked hull), `AgesMeshCollider` (static/kinematic), `AgesTerrainCollider` (TerrainData → height field) | Shapes on the body's GameObject or its children (child transforms become shape local transforms; lossy scale → shape scale). Each has material, collision preset (channel + masks), sim/query/probe/notify toggles. |
| `AgesJoint` | Connected body (or world), anchors (auto from current pose), joint frame axes, linear X/Y/Z and angular twist/swing1/swing2 motion types and limits, soft limits, drives, break force/torque, projection, collision between connected bodies. Presets in the inspector: Fixed, Hinge, Ball, Slider, Cone-twist (ragdoll). `SetDriveTarget(position, rotation)` batches to `joints_set_targets`. |
| `AgesPhysics` (static) | `Raycast`, `RaycastAll`, `SphereCast`, `BoxCast`, `CapsuleCast`, `Overlap*`, with channel or object-mask filters; `RaycastBatch(NativeArray<AgesQuery>, …)` returns a `JobHandle` running `query_range` in an `IJobParallelFor` (Burst through the `SharedStatic` table, spike 0 of the core binding). |
| `AgesPhysXMirror` (optional, on the world) | At start (and on demand) mirrors PhysX static colliders in chosen layers into the AGES world as static bodies (Box/Sphere/Capsule/Mesh/Terrain converted, cooked on first use). One-way: PhysX never sees AGES bodies. A "kinematic mirror" mode tracks moving PhysX kinematics as AGES kinematic targets. |

`AgesSurface` (optional, on a collider): walkable slope override and "no step up" for character movement (§5.5); the move package's `AgesMotionSurface` sets the same data when the move world uses the phys provider.

Contact callbacks: `AgesBody.onContactBegin/End`, `onProbeEnter/Exit` (C# events, invoked on the main thread after `events_drain`; no managed code ever runs on a worker). Joint break: `AgesJoint.onBroken`.

### 9.2 Assets (ScriptableObjects)

| Asset | Holds |
|---|---|
| `AgesPhysicsMaterial` | friction, static friction, restitution, density, drag, sleep thresholds, combine modes. Material id = FNV-1a-64 of the asset GUID. |
| `AgesCollisionSettings` (project, one) | Names of the 64 channels; presets (name → channel, block mask, overlap mask), like UE collision profiles; a block/overlap matrix editor; default preset per Unity layer, so "Import from Unity layers" seeds presets from the Physics layer collision matrix. |
| `AgesGeometryAsset` (sub-asset, generated) | Cooked blob bytes + source hash (mesh data + cook settings) for convex, mesh and terrain shapes. Geometry id = FNV-1a-64 of the source asset GUID + sub-id. Registered lazily per world context and pinned (`AGES_PHYS_REG_RETAIN`). |

### 9.3 Editor tools

- Inspectors (UI Toolkit) for every component, with computed mass/inertia readout (`body_info`) and hull stats (`geometry_info`).
- Gizmos: shapes (hulls and meshes from `geometry_triangles`), joint frames and limit cones/arcs, CoM.
- **Convert from PhysX** (`Tools/AGES/Physics/Convert Selection`): adds matching AGES components to selected objects (Rigidbody → `AgesBody`, colliders → AGES colliders, ConfigurableJoint/HingeJoint/CharacterJoint/FixedJoint → `AgesJoint` presets) and optionally disables the PhysX ones. Undo-able.
- **Cook pipeline:** an `AssetPostprocessor` re-cooks `AgesGeometryAsset`s when a source Mesh or TerrainData changes; `Tools/AGES/Physics/Cook All` and `Validate All`.
- **Physics debugger window:** live world stats (`world_stats`, per-phase times), body list (awake/asleep, island), contact points and normals (`debug_snapshot`), island colouring, joint states, event log, step/pause/single-step in Play Mode.
- Hot-swap: the core `HotSwapManager` re-registers geometry and materials (step 4) from the world's registry before `state_load`.

### 9.4 Import

- **Convex:** `Mesh` vertices (read/write not required in the editor; cook happens at import) → `convex_cook`. Default margin from the size (5.9 default rules).
- **Mesh:** vertices + triangles of all submeshes, submesh index → face material index; winding as Unity's (no flip).
- **Terrain:** `TerrainData.GetHeights` (rows along Unity +Z = forward, columns along +X = right), `heightmapScale`, holes from `GetHoles` → `AGES_PHYS_HEIGHTFIELD_HOLE`; terrain layers → per-cell materials by dominant splat weight.
- **Unity space:** up (0,1,0), forward (0,0,1), right (1,0,0), left-handed, 1 m per unit.

### 9.5 Test sample (`Packages/com.twest.ages.physics/Samples~/PhysicsSample`)

All content is procedural (cubes, capsules, a generated terrain and a generated mesh ramp); nothing third-party ships.
1. **Stacking:** a 20-box tower and a 10-row pyramid; they stay up for 60 s and fall asleep.
2. **Pile:** 1,000 mixed bodies dropped on a height field at 60 Hz, with the step time on screen.
3. **Joints:** a 12-link chain, a hinge door with limits and a motor, a cone-twist ragdoll from capsules.
4. **Queries:** a ray/sphere-cast gun with hit markers; 10,000 batched rays in a job.
5. **Coexistence:** a PhysX-built level mirrored into AGES; AGES boxes land on it while PhysX Rigidbodies keep working.
6. **Hot-swap:** a scene that keeps running while the developer rebuilds the native library.

Batch-mode validators (`<Unity> -batchmode -executeMethod Ages.Physics.Tests.Validate…`) log `AGES-PASS`/`AGES-FAIL`; they are listed in the test.

---

## 10. Tests

### 10.1 Native (ctest per area, plus `ages_host_cli`)

- **Collision layer:** every shape's raycast/sweep/overlap against brute-force references on 100k random cases (triangle-by-triangle for meshes and height fields, sampled support points for hulls); GJK/EPA distance and penetration against analytic sphere/box/capsule cases; every manifold pair kind against golden cases (box on box resting: 4 points, normal, depth within 1e-4 cm); hull cook of random point clouds (convex, volume ≤ input hull volume + margin, ≤ 255 vertices, deterministic bytes); mesh BVH contains every triangle; blob fuzz (truncation, bit flips, huge counts) never crashes and returns `AGES_ERR_CORRUPT_DATA`; spatial partition overlaps/rays vs brute force with inserts, updates, removes and time-sliced rebuilds.
- **Solver:** 20-box tower stands 10 s with drift < 0.5 cm; a 1,000-body pile comes to rest and > 95% of bodies sleep within 10 s; sphere restitution 0.5 bounce heights; friction slope stick/slip thresholds; kinematic targets reached exactly; commands (forces, impulses, teleports) match closed-form motion in free fall; events begin/end pairing; queries (with C) match brute force; state round trip byte-identical; serial vs 8-thread `parallel_for` bit-identical over 600 steps; space invariance (§8).
- **Joints and CCD:** chain of 12 holds length within 0.5%; hinge limit respected within 1°; motor reaches target speed; drive targets converge; break force triggers within one step of the threshold; plasticity; bullet (1 cm sphere at 300 m/s) never tunnels through a 1 cm wall with CCD and does without it.
- **Character provider:** sweeps, lines and overlaps of capsule and box against brute force in the three spaces; initial-overlap depth and normal against analytic cases; sort order; self-ignore; truncation; called from 8 threads at once with identical results; the layout check against `ages_move.h`; once both systems are on `main`, a CLI scenario where a move character walks up stairs built from phys statics with the provider attached and with host rounds, giving identical state blobs.
- **All:** `ages_host_cli swaptest phys` (5,000 frames, swap every 50, Z-up RH CLI space) MATCH; `readelf -d` NEEDED = libc, libm; Windows DLL imports system DLLs only; `check_phys_axes.sh`; header check.

### 10.2 Cross-OS

On a Windows machine, run the scenarios on the MinGW build and compare state blobs; only then set `AGES_CAP_DETERMINISTIC`.

---

## 11. Licence, names and records

- **Folders:** derived code only in `native/systems/phys/epic/**`. Every derived file starts with the §1a header (5.9.0, the tag, commit `3eff67728f3af055923319b71972e86b39cc77bd`, original paths) above Epic's notices kept verbatim: the `Copyright Epic Games, Inc. All Rights Reserved.` line and, where the original has it, the 5.9 line "Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt …". No MIT or SPDX tag on derived files. `src/`, `include/`, tests, the CLI scenario and all C# are ours.
- **No third-party code** in 1.0 (decision 6). No GPL/LGPL anywhere. MPL-2.0 (Eigen) is allowed unmodified in `third_party/` if a later physics feature needs it; phys 1.0 doesn't.
- **Off-limits code** (SCOPE-ALL §2): none of it is near physics. The AnimDynamics solver reference (`Engine/Private/Animation/AnimPhysicsSolver*`) has no licence and must never be read for row 17 either.
- **Names:** never Chaos, PhysX, Unreal or other trademarks in file, type, namespace, package or UI names; "Chaos-style" in docs is fine. Renamed types as in §3. Unity components use the `Ages` prefix.
- **SOURCES.md:** each ported file is added (UE path, 5.9.0, tag, commit, what changed).
- **Patents:** no known patents on this solver; it is on the FTO list (SCOPE-ALL §7.3) before shipping big.

---

## 13. Third-party

| Lib | Licence | Use |
|---|---|---|
| none | — | phys 1.0 ships only Epic-derived code and ours |
| Eigen | MPL-2.0 (allowed unmodified, project decision) | not used by phys; soft-body (`flesh`) may use it later |
| ISPC compiler | BSD-3 | not used; scalar paths only |

---

## 14. Risks and decisions needed

1. **Port size.** About 105k lines in the measured groups (maths 11k, shapes 20k, GJK 6k, contacts 12.6k, partitions 4k, collision solver 16k, evolution/islands 22k, joints 14.6k), of which maybe 40% is replaced by our flat containers. It is the longest pole; B starts against stubs (§15).
2. **Threading ABI change (§6.3)** is an ABI change: the `ages_abi.h`/`ages_plugin.h` diff, the loader's 2-line pass-through, and the Unity core binding's `parallel_for`. Until then phys runs serially (correct, slower: the 1,000-body 60 Hz goal is single-thread borderline).
3. **Determinism through island merge/split** (§7.1): if canonical ordering changes 5.9 behaviour, `PISL` holds the island graph order instead; settled by `swaptest`.
4. **ChaosSpatialPartitions is marked experimental in 5.8/5.9.** It is small and readable; if it misbehaves we port `TAABBTree` instead (9.6k lines, templated), behind the same `spatial.hpp`.
5. **Two physics worlds confuse users.** Mitigation: names, inspector banner, the PhysX mirror, and the Convert tool. Contacts between AGES bodies and PhysX Rigidbodies are not supported (one-way mirror only).
6. **Unity `FixedUpdate` coupling:** AGES steps in the same fixed loop as PhysX, but the two don't exchange forces. Character controllers keep using PhysX unless row 5 moves to AGES queries.
7. **Float ABI with double internals:** large-world precision is limited by the float ABI; `world_shift_origin` covers floating-origin hosts. Double positions are a later minor-version addition (ARCHITECTURE §9).
8. **gen_bindings mapping:** add `"phys": ("physics", "Ages.Physics")` to `SYSTEMS` in `scripts/gen_bindings.py` (part of the binding core); otherwise the package is `com.twest.ages.phys` / `Ages.Phys`.
9. **Move provider coupling:** the bridge types are a copy of move API 1.0. If move changes them, the compat check fails and phys adds a new provider entry (minor version) rather than changing these structs. Also needed: move must re-attach providers after its own hot-swap (a function pointer can't be state); raised with the move lead.
10. **Header location:** the notes named `native/systems/phys/include/ages/` (done) and derived headers under `native/systems/phys/epic/include/` (done). `ages_physcore` is a static library from `phys/epic/core`, not `native/epic/`, so the top-level `ages_epic` stays small; other systems link it explicitly.

---
