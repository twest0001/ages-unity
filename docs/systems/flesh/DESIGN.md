# Flesh: design (ages_flesh)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **flesh**: volumetric (tetrahedral FEM) soft bodies. Skeleton-driven tissue with fat jiggle, muscle contraction and bulge, soft attachment to bones, collision with simple shapes, and a high-resolution render mesh carried by the simulation tetrahedra. It is a port of the CPU parts of UE 5.9's flesh simulation (Chaos soft-body XPBD and the flesh collection data model).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree.

---

## 0. Decisions at a glance

1. **One library, CPU only.** `ages_flesh` holds cooking, simulation and render-mesh deformation. No GPU code and no shaders in v1. Unity uploads the deformed vertex stream.
2. **XPBD with the fixed corotated model** (`FXPBDCorotatedTetrahedralConstraints`), Gauss-Seidel in graph-coloured batches, fixed substeps. UE's other solver paths (force-based Newton/CG, the deformable Gauss-Seidel "main constraint") are not in v1.
3. **Muscles by rest-shape modification.** Activation shortens the rest shape along a per-tet fiber direction (`ModifyDmInverseFromMuscleLength`), with volume compensation. The fiber field comes from a Poisson solve between painted origin and insertion vertices (`Chaos/Math/Poisson.h`).
4. **Our own tet mesher in v1.** A voxel lattice tetrahedralizer (MIT, ours) plus import of `.msh` / TetGen meshes in the editor. UE's isosurface stuffing is M2. fTetWild is left out (§3).
5. **No link to `phys` or `cloth`.** Systems never link each other. Colliders and bone transforms come from the host every step. `cloth` is not on `main` yet, so `flesh` carries its own XPBD kernel; a later change may move the shared parts to `native/epic/softs/`.
6. **Host units and axes at the boundary, metres inside.** Material values are SI (Pa, kg/m³). The maths is rotation invariant, so the only direction the library needs is the gravity vector the host passes.
7. **Deterministic** (`AGES_CAP_DETERMINISTIC`): fixed colour order, `-ffp-contract=off`, `ages_core` maths wrappers, results independent of the thread split.
8. **Same shape as `cloth`'s contract** (instances, step items, range entry points, deform frame, collider type numbers) so a host that has learned one knows the other.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Cook a flesh asset from a tet mesh; corotated XPBD solve with colouring and substeps; kinematic vertices skinned to bones; gravity and damping; surface embedding and deform; plugin, state, hot-swap; Unity component that deforms a mesh |
| M2 | Soft attachments (position targets), inter-tissue volume constraints, collision with sphere / capsule / box / plane, voxel lattice mesher, editor painting of kinematic and attachment weights |
| M3 | Muscles: fiber field, length-driven and host-driven activation, inflation; muscle debug view |
| M4 | Isosurface-stuffing mesher, deformable solver parity (after the plugin source is read), training-data export for `mldeformer` |

---

## 2. Port map (UE 5.9 → AGES)

Legend: **PORT** algorithm ported into `epic/`, renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code. **SKIP** not used.

Paths are relative to `Engine/Source/Runtime/Experimental/`. Line counts are of the cached files.

### 2.1 Verified (files read or present in the local UE 5.9.0 source tree)

| UE source | Decision | Notes |
|---|---|---|
| `Chaos/{Public,Private}/Chaos/XPBDCorotatedConstraints.{h,cpp}` (177 + 581) | **PORT** | The core: `DmInverse`, rest volume, per-tet `mu`/`lambda` from E and nu, the two XPBD constraints (`GetPolarDelta` then `GetDeterminantDelta`), gradients, muscle and inflation rest-shape edits, colouring and batched apply. `bRecordMetric`, stats and deprecated aliases SKIP. |
| `ChaosCore/Public/Chaos/ImplicitQRSVD.h` | **PORT** | `PolarDecomposition` 3×3 and what it calls (Givens rotations, SVD). Scalar path only. |
| `Chaos/{Public,Private}/Chaos/GraphColoring.{h,cpp}` | **ADAPT** | Only the element colouring used by the constraint (`ComputeGraphColoringParticlesOrRange`): particles with zero inverse mass don't create conflicts. |
| `Chaos/{Public,Private}/Chaos/SoftsEvolution.{h,cpp}` (556 + 641) | **ADAPT** | Substep order only: damping, kinematic update, Euler initial guess, constraint `Init` (reset lambdas), iterations (constraints then collisions), velocity update, post-substep. The rule-function registry, groups and linear-system path SKIP. |
| `Chaos/{Public,Private}/Chaos/PBDSoftsSolverParticles.h`, `PerParticleDampVelocity.h` | **ADAPT** | Particle layout (`X`, `P`, `V`, inverse mass) and local damping. |
| `Chaos/Public/Chaos/Math/Poisson.h` (658), `Math/Krylov.h` | **ADAPT** | `ComputeDeInverseAndElementMeasures`, `Laplacian`, `ComputeFiberField`, the conjugate-gradient solver. Debug prints SKIP. `RowMaj3x3SetRow` writes `Values[i]` into every column (looks like an upstream bug): don't copy it. |
| `Chaos/{Public,Private}/Chaos/PBDSoftBodyCollisionConstraint.{h,cpp}` (268 + 1647) | **ADAPT** | Particle-versus-shape projection with friction for our four shape types. Generic implicit-object dispatch, CCD, ISPC kernels and planar-constraint generation SKIP. |
| `Chaos/…/GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.{h,cpp}` | **ADAPT** | Binding record per render vertex: parent indices (4, or 3 on a surface triangle), barycentric weights, offset, mask. |
| `…/Facades/CollectionKinematicBindingFacade`, `…PositionTargetFacade`, `…VolumeConstraintFacade` | **ADAPT** | Data layout of bone bindings, position targets (stiffness, damping, anisotropic, zero rest length) and volume constraints. |
| `…/Facades/CollectionMuscleActivationFacade.{h,cpp}` (muscle data) | **ADAPT** | `FMuscleActivationData`: origin/insertion pair and rest length, fiber matrices, contraction volume scale, fiber length ratio at max activation, length-ratio threshold, inflation. `SetUpMuscleActivation` logic. Streamlines and inverse activation SKIP. |

### 2.2 Checked after the full 5.9 source arrived

| UE source | Finding | Our state |
|---|---|---|
| `Chaos/…/Deformable/MuscleActivationConstraints.{h,cpp}` | Length-based activation is linear: 0 at ratio >= 1, 1 at the threshold; threshold and fiber ratio lie in (0, 1). Origin and insertion are one vertex each; an optional curve reshapes the ramp. | Ramp ported (`epic/solver/muscle.cpp`). We measure between centroids. No curve. |
| `Chaos/…/Deformable/ChaosDeformableSolver.cpp` | `AlphaJ` per tet is the mean of a per-vertex `Inflation` attribute times a multiplier, 1 when absent. Poisson ratio comes from `Incompressibility`, 0.3 when absent. | `AlphaJ` = 1; no inflation map yet. Poisson ratio is one asset value, default 0.45 (our choice). |
| `ChaosDeformableSolverTypes.h` (`FDeformableXPBDCorotatedParams`) | Batch size 5, threshold 5. | Same values. |
| `ChaosFleshNodes` `SetFleshDefaultProperties` | Density 1, stiffness 1e6, damping 0, incompressibility 0.6, inflation 0.5 (engine units and mappings). | Our defaults are in SI and are our own. |
| `ChaosFlesh` `TetAndSurfaceBindings.cpp` | Inside a tet: barycentric. Else closest surface triangle within a radius; else reparented through neighbours. | Ported (`epic/cook/binding.cpp`) with no radius, so nothing is orphaned. The offset is applied in a deformer-graph asset that is not source; we rotate it with the tet. |
| `Chaos/Math/Poisson.h` `ComputeFiberField` | u = 1 on origins, 2 on insertions, fiber = normalized gradient. | Ported (`epic/cook/fiber.cpp`). |
| `ChaosFlesh` third party | No `.tps` file in the plugin. | Nothing to record. |

Still unread or not ported: the deformable weak (position-target) constraint and collision spring (our XPBD springs stand in), and the isosurface-stuffing mesher (our lattice mesher stands in).

### 2.3 Left out, and why

| Not ported | Why |
|---|---|
| UObject components, assets, Dataflow nodes and editor (`ChaosFleshEditor`, `ChaosFleshNodes` UI) | Editor and reflection layer; we write our own Unity tools |
| `ChaosFleshDeprecated` nodes, `ChaosFleshGenerator` (ML training) | Deprecated; the generator belongs to `mldeformer` later |
| Force-based solver (`SoftsEvolutionLinearSystem`, Newton + CG) | Second solver path, expensive; XPBD covers games |
| Muscle streamlines and inverse activation | Authoring-time research feature; needs the plugin source first |
| GPU deformer (flesh deformer graph) | Needs the `deform` system; CPU embedding is enough for v1 |
| Self-collision and soft-soft collision | Cost; revisit after `cloth` lands its self-collision |
| Two-way coupling with rigid bodies | Needs a `phys` coupling contract (host-mediated), later |
| ISPC kernels | Scalar C++ only in v1 |

---

## 3. Third party and legal

- **No `.tps` file** was found under the cached folders we port from. The `ChaosFlesh` plugin has none either.
- **No Eigen** in the files we port. If a later port needs it, MPL-2.0 Eigen goes unmodified in `third_party/`.
- **fTetWild (MPL-2.0)** is allowed by project policy but left out: it brings a large dependency set (geometry libraries, Eigen), is slow, and the editor can import its output meshes instead.
- **No GPL/LGPL.** TetGen itself is AGPL: we never ship or link it. We only read its simple `.node`/`.ele` text format with our own parser.
- **Freedom to operate** (SCOPE-ALL §2.1): FEM muscle/flesh simulation, and the XPBD patent family also flagged for `cloth`, need a patent check before distribution. The EULA grants no express patent licence.
- **Names:** "flesh" and "soft body" only. No Epic product names.
- Derived code lives only in `native/systems/flesh/epic/` (and `Packages/com.twest.ages.flesh/Runtime/EpicDerived/` if C# is ever ported, none planned), with the ARCHITECTURE §1a header and Epic's notices. The package ships `LICENSE-UnrealEngine-EULA.md`, `NOTICE.md`, the fork notice and the royalty text.

---

## 4. Data model and cooking

**Flesh asset** (cooked blob, kind `FLSH`), host independent:
- tet mesh: rest positions (stored in metres), 4 indices per tet, all reoriented to positive volume;
- per vertex: lumped mass from density, kinematic flag, bone influences (up to 4);
- per tet: Young's modulus, Poisson ratio, `AlphaJ`, muscle id (or none), fiber basis;
- per tet colour batches (computed at cook, so loading is cheap and the order is fixed);
- position targets, volume constraints;
- muscles: origin and insertion vertex, rest length, parameters;
- bone name ids and inverse bind transforms;
- material defaults (damping, thickness, friction).

**Binding blob** (kind `FBND`): per render vertex 4 parent vertex indices, barycentric weights, offset in the tet's rest frame, mask; plus the asset's content hash.

**Cooking** (`ANY` thread, may use `parallel_for` when the caller asks):
1. `tetrahedralize`: closed triangle surface → lattice tets (M2).
2. `asset_cook`: validate (indices, finite values, positive volume after reorientation, no duplicate vertex in a tet), compute masses, colours, fiber fields.
3. `binding_cook`: for each render vertex find the containing tet, else the closest surface triangle; store barycentrics and the offset for outside vertices.

Both blobs are untrusted on load: every size, index and float is checked.

---

## 5. Simulation

Per step, per instance (our own scheduling around the ported kernels):

```
dt_sub = min(dt, max_dt) / substeps
kinematic targets = skin(rest kinematic vertices, bones)        # LBS, interpolated across substeps
muscle activation = host value, or from origin-insertion length ratio (a negative host value; matches 5.9 MuscleActivationConstraints.cpp)
for each muscle tet: DmInv = ModifyDmInverseFromMuscleLength(...)
for s in substeps:
    local damping
    P = X + V*dt_sub + g*dt_sub^2  (dynamic);  P = kinematic target (kinematic)
    reset lambdas
    for it in iterations:
        for colour in colours: parallel batches: polar constraint, then det constraint
        position targets, volume constraints   (own XPBD springs)
        collisions (shape projection + friction)
    V = (P - X)/dt_sub ;  X = P
```

Ported behaviour to keep (and to check in the validator): the determinant constraint does nothing when `J - AlphaJ < tol`, so **by default only expansion is corrected**; compression is resisted by the corotated term alone. `AGES_FLESH_PARAM_TWO_SIDED_VOLUME` (our addition) also resists compression; tissue that must hold its volume should set it. Either constraint's compliance becomes zero when its stiffness exceeds `1/SMALL_NUMBER` in UE's stiffness unit (1e10 Pa); a tet with a kinematic vertex gets `AlphaJ = 1`.

**Porting trap:** Chaos `PMatrix` multiplies in the reverse of math order (`A * B` is the math product B·A). `F = DmInv * Ds` in the source is math `F = Ds · Dm⁻¹`. Port the maths into our column-vector 3×3 type, not the operator order.

**Rigid motion.** The simulation runs in world space. `component_to_world` places kinematic targets; `velocity_scale` (0..1) controls how much of the component's motion the tissue feels, and a teleport flag moves the state without adding velocity.

**Failure safety.** Non-finite positions after a step reset the instance to the skinned pose and set `AGES_FLESH_STATE_RESET`.

---

## 6. Threading

- `step` (MAIN) fans out over instances, and over colour batches for a single large instance, through `host->parallel_for` (`AGES_CAP_HOST_PARALLEL`).
- `step_range` and `deform_range` (RANGE) let Unity jobs own the split; each item's instance is touched by that call only; no allocation, no host callbacks except logging.
- All scratch is allocated at instance creation.

---

## 7. C ABI

Contract: `native/systems/flesh/include/ages/ages_flesh.h` (public, our code, MIT). Internal C++ interfaces between the native tracks: `native/systems/flesh/epic/include/ages/flesh/` (derived, EULA).

Function groups: defaults; cooking (`tetrahedralize`, `asset_cook`, `binding_cook`); asset registration; instances (create, destroy, params, commands); step; deform; read-back, debug lines, stats. State blob chunks: instances (`FINS`, required) with particle positions, velocities and activations. Assets are re-registered by the host after a swap with the same ids.

---

## 8. Unity package `com.twest.ages.flesh` (namespace `Ages.Flesh`)

| Piece | Content |
|---|---|
| `Runtime/Generated/AgesFlesh.g.cs` | from `gen_bindings.py` |
| `FleshSystem` | `SystemHandle` for the table, asset registration, swap re-registration |
| `FleshAsset` (ScriptableObject) | source tet mesh (or surface + voxel size), material, muscles, painted weights, cooked blobs |
| `FleshBody` (component) | on a `SkinnedMeshRenderer`; bone map, params; writes deformed positions/normals to a mesh vertex buffer |
| `FleshCollider` (component) | sphere, capsule, box, plane |
| `FleshWorld` | gathers bones and colliders, schedules `step_range` then `deform_range` as `IJobParallelFor` after animation (`LateUpdate`), completes before rendering |
| `.msh` / TetGen importer | our own `ScriptedImporter` |

**Editor** (`docs/EDITOR-UX.md`): inspectors with `AgesInspector` (cook status, issues with fix buttons); `Window/AGES/Flesh/Flesh Editor` (preview, tet view with slice plane, paint kinematic / attachment / muscle weights, origin-insertion picking, one-click cook); `Window/AGES/Flesh/Flesh Debugger` (live instances, `debug_lines`, timings, activation plot, hot-swap chip); Scene view gizmos and handles for colliders; `Assets/Create/AGES/Flesh Asset`; `GameObject/AGES/Flesh Body`; undo everywhere; no modal dialogs.

---

## 9. Dependencies on `main`

| Needs | State on `main` |
|---|---|
| Native core, loader, `ages_plugin.h`, `ages_add_system` | yes |
| `com.twest.ages` binding core, `gen_bindings.py` | yes; no table entry needed (`flesh` maps to `com.twest.ages.flesh` / `Ages.Flesh`), but the generator errors until that package folder exists |
| `com.twest.ages.editor` (EditorKit) | yes |
| `phys` (SCOPE row 1) | on `main`; not linked. Its world could later supply colliders through the host |
| `cloth` (row 6) | **not** on `main`; no code dependency |
| `mldeformer` | consumer later (flesh as the training source) |
| `geom` | not linked; a host may use it to prepare closed surfaces |

---

## 10. Tests and validator

**ctests** (`native/systems/flesh/tests/`): ABI sizes; one tet at rest stays at rest; stretched tet recovers; volume of a squashed cube returns within 5 % (two-sided volume); colouring has no two tets sharing a dynamic vertex in a colour; polar decomposition of rotation × stretch returns the rotation; inverted tet recovers; fiber field points origin→insertion on a bar; contraction shortens a bar by the expected ratio; collision keeps vertices outside a sphere; barycentric embedding of rest pose reproduces the render mesh to 1e-5; determinism (1 vs 8 workers, byte-identical state); space invariance (rotated and left-handed hosts give rotated results); state save/load round trip; fuzz of both blobs and the state blob; hot-swap through `ages_host_cli`.

**Unity validator** (`Tools/AGES/Flesh/Validate`, logs `AGES-PASS`/`AGES-FAIL`): bindings sizes against `layout_dump.c`; cook a procedural capsule; 120 steps stay finite and inside bounds; kinematic vertices follow a rotating bone; deform output matches rest at rest; swap library mid-run and compare; no managed allocation per frame; player compile check.
