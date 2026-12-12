# Hair strands: design (ages_hair)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **hair**. Strand-based hair and fur: groom cooking, binding to a skinned mesh, guide simulation, strand interpolation, and strand rendering in URP.

| Contract | What it is |
|---|---|
| `native/systems/hair/include/ages/ages_hair.h` | Public C API: cooking, assets, instances, per-frame simulation, LOD |
| `native/systems/hair/include/ages/ages_hair_asset.h` | Cooked blob layout; its records are also the GPU buffer layout |
| `native/systems/hair/epic/internal/ages/epic/ages_hair_epic.h` | C declarations of the ported kernels and cook algorithms |
| `native/systems/hair/src/hair_cook.h` | Internal seam between the plugin and cooking |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (`SOURCE-hair.txt`). Cached: the plugin's `Shaders/`, `Source/HairStrandsCore`, `Source/HairStrandsSolver`; `Engine/Shaders/Private/HairStrands`, `HairBsdf.ush`; `Engine/Source/Runtime/Renderer/Private/HairStrands`.

**Reading status.** The whole 5.9.0 source became available during the port: `HairShadingCommon.ush`, then missing, is ported with the BSDF. `HairStrandsDeformer` and `HairStrandsDataflow` are still known by name only (both SKIP). The port map is based on file lists, function signatures and the parts of the files read for the design and port, not a full read of every file. Generated guides use the original's bucketed curve pick; its farthest-point sampler (rigged guides) is not ported.

---

## 0. Decisions at a glance

1. **We port the solver kernels, not the VFX system.** UE simulates grooms through the UE particle system. The constraint maths is readable HLSL in the HairStrands plugin; the module graphs that call it are `.uasset` content, which the source tree we read does not contain. So the kernels are **ported** into `epic/`, and the substep loop around them is **our own** (§4).
2. **Guides are simulated on the CPU, in the library.** Guides don't interact inside a step, so one RANGE call runs every substep for a range of guides. That fits the ABI, runs under Burst jobs, hot-swaps, and can be tested with no GPU. A GPU backend that compiles the same kernels as compute shaders is milestone M5.
3. **Strands are interpolated and drawn on the GPU.** The library outputs only per-guide-point displacements and skinned root vertex data; a shader with the ported interpolation moves the render strands (in the vertex stage today; a compute pass comes with shadows and motion vectors).
4. **Simulation is in instance-local space** (UE's `bLocalSimulation` default), with the instance's linear and angular motion fed in as fictitious forces, scaled by two artist factors.
5. **Fixed time step.** `steps_per_second` (default 120) with an accumulator, a per-frame step cap, and interpolated output. Meant to be deterministic; `AGES_CAP_DETERMINISTIC` is claimed only once a cross-platform test proves it.
6. **CPU-sized guide counts.** UE's default guide density is 0.1 of the strands. We keep it, and add `max_guides` (default 4,096), our own cap, so a 100k-strand groom stays affordable on the CPU.
7. **Rendering is a new, much smaller renderer.** UE's strand renderer (visibility buffers, voxel pages, deep shadows, composition: about 30k lines under `Renderer/Private/HairStrands`) is bound to its renderer. We draw camera-facing strand strips with coverage-corrected width and port the hair BSDF.
8. **Importers are host-side.** The library cooks flat curve arrays. Unity reads Alembic curves (through Unity's Alembic package when present), `.hair` files, or our procedural scalp generator. No Alembic library is vendored.

---

## 1. Milestones

| M | Content |
|---|---|
| M1 | Cook (resample, shuffle, guides, interpolation weights); angular-spring + stretch-spring solver; gravity, air drag; sphere and capsule colliders; unbound grooms; GPU interpolation; URP strand pass with the BSDF's direct light; main-light shadow casting; hot-swap |
| M2 | Binding to a skinned mesh; local-space inertia, teleport reset; box colliders; curve LOD; groom editor window; multiple-scattering approximation; shadow receiving |
| M3 | Cosserat-rod solver (stretch and bend rods with orientations); strand-strand velocity grid (viscosity); debugger window |
| M4 | RBF fitting of a groom to a morphed or different mesh; compute rasteriser for sub-pixel strands; self-shadowing (deep opacity) |
| M5 | GPU solver backend from the same kernels; elastic-rod and direct tridiagonal solver |

---

## 2. Port map (UE 5.9 → AGES)

**PORT** = algorithm ported and renamed, engine types removed. **ADAPT** = ported but restructured. **OWN** = our code instead. **SKIP** = not used. Paths are relative to `Engine/Plugins/Runtime/HairStrands/` unless they start with `Engine/`.

### 2.1 Simulation (CPU, `native/systems/hair/epic/`)

| UE 5.9 source | Decision | What |
|---|---|---|
| `Shaders/Private/HookeSpringMaterial.ush` | **PORT** | Distance springs spanning 1 point (stretch), 2 (bend) and 3 (twist): compliance, XPBD multiplier update, red/black solve, root-to-tip projection |
| `Shaders/Private/AngularSpringMaterial.ush` | **PORT** (M1, default solver) | Bishop material frames; angular spring toward the rest direction in the parent frame |
| `Shaders/Private/CosseratRodMaterial.ush` | **PORT** (M3) | Stretch rod with orientation, bend/twist rod with rest Darboux vector |
| `Shaders/Private/StaticCollisionConstraint.ush` | **PORT** | Hard and soft contact response with static and kinetic friction |
| `Shaders/Private/StrandsExternalForce.ush` | **PORT** | Air drag (linear + quadratic) and its gradient |
| `Shaders/Private/DataInterfaceHairStrandsTemplate.ush` | **ADAPT** | Node mass and inertia, implicit-drag integration with local-space fictitious forces, velocity update, guide smoothing, root-triangle frames, world↔local |
| `Shaders/Private/DataInterfaceVelocityGridTemplate.ush` | **PORT** (M3) | Particle-to-grid and grid-to-particle velocity blend |
| `Shaders/Private/ElasticRodMaterial.ush`, `DirectSolver.ush` | **PORT** (M5) | — |
| `Shaders/Private/ConstantVolumeMaterial.ush`, `DataInterfacePressureGridTemplate.ush` | **SKIP** | Volume springs and the pressure projection: high cost, little visual value on a CPU budget |
| `Source/HairStrandsCore/{Public,Private}/GroomAssetPhysics.{h,cpp}` | **ADAPT** | Defaults and parameter meanings only (`default_params`) |
| `Source/HairStrandsCore/Private/<particles>/*`, `Source/HairStrandsSolver/*`, `Source/HairStrandsDeformer/*` | **SKIP** | UObject, VFX-system and deformer-graph plumbing. The 5.9 `HairStrandsSolver` module is a component that drives deformer-graph assets and holds no constraint maths |

### 2.2 Cooking and binding (CPU, `native/systems/hair/epic/`)

| UE 5.9 source | Decision | What |
|---|---|---|
| `Source/HairStrandsCore/Private/GroomBuilder.cpp`, `FHairStrandsDecimation` | **PORT** | Curve shuffle for continuous LOD, curve and vertex decimation (area metric), guide selection from strands |
| same file, `HairInterpolationBuilder` | **PORT** | Two guides per strand (`HAIR_INTERPOLATION_MAX_GUIDE_COUNT`), distance metric, weights, optional randomisation |
| `Source/HairStrandsCore/Private/GroomBindingBuilder.cpp`, `GroomBinding_RootProjection` | **ADAPT** | Root-to-surface projection: closest triangle through a grid, barycentrics, unique triangle list |
| same file `GroomBinding_RBFWeighting`, `GroomRBFDeformer.cpp` | **PORT** (M4) | RBF sample selection and weights; uses the vendored `third_party/eigen` unmodified |
| `Source/HairStrandsCore/Private/HairStrandsDatas.cpp` | **ADAPT** | Attribute meanings only; our blob layout is our own |
| `HairDescription`, `GroomAsset`, DDC, bulk-data streaming | **SKIP** | UObject asset layer |

### 2.3 GPU (`Packages/com.twest.ages.hair/Shaders/EpicDerived/`)

| UE 5.9 source | Decision | What |
|---|---|---|
| `Engine/Shaders/Private/HairStrands/HairStrandsInterpolation.usf` | **ADAPT** | Guide displacement applied to strand points; keep the simulation and culling paths, drop permutations for deformers, ray tracing, groom cache |
| `HairStrandsTangent.usf`, `HairStrandsSkinUpdate.usf` | **PORT** | Tangents; root triangle frames from skinned positions |
| `HairStrandsClusterCulling.usf` | **ADAPT** (M2) | Screen-size LOD: curve count and width scale |
| `HairStrandsVertexFactory.ush` | **ADAPT** | Strip expansion and coverage from the vertex id; no vertex-factory framework |
| `Engine/Shaders/Private/HairBsdf.ush` | **ADAPT** | Longitudinal and azimuthal scattering (R, TT, TRT) and the multiple-scattering approximation; G-buffer inputs become our struct |
| `HairStrandsVisibilityRasterCompute.usf` | **ADAPT** (M4) | Compute rasteriser |
| `HairStrandsDeepShadow*`, `HairStrandsDeepTransmittance*` | **ADAPT** (M4) | Self-shadowing |
| `HairStrandsEnvironmentLighting*`, `Voxel*`, `Composition*`, `Visibility*` (other), `Debug*`, `Raytracing*`, `HairCards*` | **SKIP** | Bound to UE's renderer, or cards |

**Not in scope:** hair cards and mesh LODs (and the card generator), groom caches, strand ray tracing, virtualised groom geometry, Dataflow nodes, the groom editor and import UI, follicle masks and strand texture bakes.

---

## 3. Data model

- **Groom** = one hair group: render strands, guides, per-strand interpolation records. Cooked to a blob (`AGES_HAIR_ASSET_GROOM`). A hairstyle with several groups is several grooms.
- **Binding** = the groom's roots on one rest mesh (`AGES_HAIR_ASSET_BINDING`): per curve a unique-triangle index and barycentrics, plus the unique vertex list. The host skins **only those vertices** each frame.
- **Instance** = groom + optional binding + simulation parameters + state.

Rest data is in **groom space** (host units). A binding records the rest mesh it was built against; a different vertex count or index hash is refused.

Cooked sections are GPU-ready records (`ages_hair_asset.h`): the host uploads them straight from the blob with no conversion.

**Root triangle frame** (our convention; the C and HLSL code must match exactly): origin at the barycentric point; `x = normalize(v1 − v0)`, `z = normalize(cross(v1 − v0, v2 − v0))`, `y = cross(z, x)`. The same formula is used in rest and deformed poses, so handedness cancels. A degenerate triangle gives the identity rotation.

---

## 4. Simulation

One substep for one guide of `P` cooked points (`P` ∈ {4, 8, 16, 32}). The solver works on `P + 1` **nodes**, as the kernels expect: node 0 is a virtual node one edge length behind the root (opposite the first edge), node 1 is the root. Nodes 0 and 1 are kinematic (inverse mass 0); only later nodes move. The virtual node never leaves the library: deltas are per cooked point.

1. Attach nodes 0 and 1 to the skinned root frame, interpolated across substeps.
2. Previous position ← position. Add gravity and air drag; integrate with the implicit drag gradient and, for local-space motion, the fictitious linear, Euler, Coriolis and centrifugal terms.
3. Reset XPBD multipliers; compute compliance and weight per constraint.
4. `iterations` times: stretch; bend (angular spring, or Cosserat rods); collision.
5. Optional projection passes (root to tip) for stretch, bend and collision.
6. Velocity ← (position − previous) / dt.

The kernels' two-colour ordering inside a strand is kept: UE solves one colour in parallel and our sequential sweep of the same colour gives the same result wherever constraints of one colour share no node (stretch, bend, twist and angular springs).

Kernels work in **cm, g, s** as UE does, so its constants stay valid. The library converts from host units with `space.meters_per_unit` at the boundary. Stiffness is a Young modulus in GPa.

Teleport: when the instance moves more than `teleport_distance_m` in a frame, or on `AGES_HAIR_FRAME_RESET`, guides snap to the skinned rest shape with zero velocity.

**Colliders** are host-supplied spheres, capsules and oriented boxes with velocities, in world space. Signed distance code is our own; the contact response is the ported kernel. The host can fill them from Unity colliders or from `phys` bodies; `hair` links neither.

**Budget** (estimate, not measured): 2,000 guides × 8 points × 5 substeps × 5 iterations is about 400k point updates per frame, expected to be near 2 ms across 8 workers. Not measured yet.

---

## 5. C ABI

System name `hair`, API 1.0, state schema 1, capabilities `STATE_SAVE | BATCH_JOBS | DEBUG_SNAPSHOT` (`DETERMINISTIC` once tested).

| Group | Functions | Thread |
|---|---|---|
| Defaults | `default_params`, `default_cook_settings` | ANY |
| Cooking | `groom_cook` (ANY), `binding_cook` (MAIN: reads the registered groom); both stream to an `ages_writer` and may use `parallel_for` | editor |
| Assets | `asset_register`, `asset_unregister`, `groom_info`, `binding_info` | MAIN / READ |
| Instances | `instance_create`, `instance_destroy`, `instance_set_params`, `instance_get_params`, `instance_info` | MAIN / READ |
| Frame | `frame_begin` (MAIN) → `simulate_range` (RANGE, N calls) → `frame_end` (MAIN) | |
| LOD | `lod_evaluate` | READ |
| Debug | `debug_guides` | READ |

`frame_begin` takes one `ages_hair_frame_input` per instance (transform, skinned unique vertices, colliders, wind, output views) and returns the number of work items; an item is one guide. `simulate_range` writes `ages_hair_gpu_guide_delta` (displacement from the skinned rest position, instance space) into that instance's output view. No call allocates after the first frame of a given instance set.

**State** (chunks, in this order): `HRPL` instance handle pool; `HRIN` instances (asset ids, groom hash, counts, parameters, accumulator, last transform and velocity); `HRSM` for each simulated instance the node positions, previous positions, velocities, previous and current offsets and the last root motion. Material frames are rebuilt every step. Assets are re-registered by the host.

Errors: `AGES_HAIR_ERR_BINDING_MISMATCH` (-100), `AGES_HAIR_ERR_BAD_CURVES` (-101).

---

## 6. Rendering (URP, Unity 6000.7 / URP 17.7)

**As built**: one forward pass drawn by `HairRenderer`, interpolating in the vertex shader. The plan, `AgesHairRendererFeature`, RenderGraph only:

1. **Interpolate** (compute): rest points + interpolation records + guide deltas + skinned root vertices → strand positions and tangents.
2. **LOD** (M2): `lod_evaluate` gives curve fraction and width scale. Curves are shuffled at cook time, so drawing the first `n` curves is a valid LOD.
3. **Shadow casting**: strips into URP's main-light shadow map.
4. **Forward pass**: indirect procedural draw, `6 × segments` vertices, no vertex buffer. Strands thinner than a pixel are widened to a pixel and faded by coverage (alpha-to-coverage with MSAA, stochastic alpha otherwise).
5. **Shading**: ported BSDF for the main light and additional lights; ambient from the probe SH.

Motion vectors use the previous frame's strand buffer. Transparent sorting against other transparents is not handled in M1.

---

## 7. Unity binding and editor (`com.twest.ages.hair`)

Depends on `com.twest.ages` and `com.twest.ages.editor`. Follows `docs/EDITOR-UX.md`.

**Runtime.** `AgesHairWorld` (batches all instances: gathers inputs, calls `frame_begin`, schedules a Burst job over `simulate_range`, calls `frame_end`), `AgesHair` component (groom, binding, material, physics profile, `SkinnedMeshRenderer`), `AgesHairCollider` (sphere, capsule, box; or reads a Unity collider). Runs in `LateUpdate`, after animation. Root vertices are skinned by a Burst job from bone matrices (blend shapes included), because GPU skinning results arrive too late to simulate with.

**Assets** (`Assets/Create/AGES/Hair/…`, each with an `AgesInspector`, `[Icon]` and `CookStatusView`): `AgesHairGroom` (source curves + cook settings → cooked bytes), `AgesHairBinding` (groom + mesh), `AgesHairPhysics` (simulation parameters with along-strand curves), `AgesHairLook` (colour/melanin, roughness, scatter).

**Importers.** `ScriptedImporter` for `.hair`; Alembic curves behind a version define for `com.unity.formats.alembic`; `Tools/AGES/Hair/Create Hair On Selected Mesh` (our procedural scalp and fur generator, so samples need no third-party assets).

**Windows.**

| Menu | Content | Milestone |
|---|---|---|
| `Window/AGES/Hair/Groom Editor` | Preview (strands, guides, guide influence colours, curve-count slider), cook settings, counts and sizes, issue list with fixes | M2 |
| `Window/AGES/Hair/Hair Debugger` | Live instances: guide counts, steps per frame, solve time plot, colliders, reset, pause and step, native log, library status | M3 |

**Scene view:** overlay toggles for guides, root frames and colliders; collider handles with Undo.

**Validation issues:** groom with fewer than 2 points on a curve; guides over `max_guides`; binding built for another mesh (fix: rebuild); roots farther than a threshold from the surface; no physics profile (fix: create default).

---

## 8. Dependencies on `main`

| Needs | Used for |
|---|---|
| `native/include/ages/ages_abi.h`, `ages_plugin.h`, `ages_anim_types.h` | ABI, `ages_asset_id`, `ages_asset_header` |
| `ages_core`, loader, `ages_host_cli` | containers, state chunks, swap test |
| `com.twest.ages`, `com.twest.ages.editor`, `scripts/gen_bindings.py` | binding, editor kit |
| `native/third_party/eigen` | M4 RBF only |
| Animation packages (`com.twest.ages.anim`) | none at link time; hair reads `SkinnedMeshRenderer` bones, so it works with Animator or with AGES animation |

---

## 9. Tests and validator

**Native ctests** (`ages_hair_<name>`): `defaults_match_ue`, `cook_determinism`, `cook_validation` (NaN, bad offsets, 1-point curves), `asset_fuzz`, `guide_selection`, `binding_projection`, `rest_stable` (no force → no motion), `inextensible` (hanging strand length within 1 %), `cantilever_droop` (stiffer droops less), `air_drag_terminal_velocity`, `collision_no_penetration`, `friction_holds`, `teleport_reset`, `space_invariance` (Z-up host gives the rotated result), `range_split_invariance`, `state_roundtrip`, `fuzz_state`, `validation`. CLI scenario `hair` for `swaptest`.

**Unity validator** `Ages.Hair.Editor.AgesHairValidators.RunAll` (`AGES-PASS`/`AGES-FAIL`): `bindings.sizes`, `shader.layout`, `cook.sample`, `sim.matches_native_golden`, `interp.rest_identity` (zero deltas reproduce rest strands), `interp.follows_guides`, `render.no_nan`, `hotswap.no_pop`, `editor.audit`, `editor.windows`, `editor.undo`.

---

## 10. Legal and risk

- **Licence.** Everything under `epic/` and `Shaders/EpicDerived/` is EULA only, with the derived-file header. No `.tps` file exists under the HairStrands plugin folders fetched; any new folder is re-checked when fetched.
- **Patents (open).** XPBD and Cosserat-rod constraint methods come from published research; `SCOPE-ALL` §2 and §7 ask for a freedom-to-operate check on this family before release.
- **Third party.** Eigen (MPL-2.0) unmodified in `third_party/`, M4 only. No GPL/LGPL. No Alembic vendoring.
- **Names.** "Hair" and "groom" (generic industry term). No Epic product names; the particle-system source files appear only in derived-file headers and `docs/SOURCES.md`.

| Risk | Mitigation |
|---|---|
| Our substep loop differs from UE's module graphs, so feel differs | Kernels and parameter defaults are UE's; tune loop order with the tests above; document differences |
| CPU solve too slow | `max_guides` cap, per-instance rate LOD, SIMD over 4 equal-length guides; M5 GPU backend |
| Thin-strand aliasing in URP | Coverage-corrected width in M1; compute rasteriser in M4 |
| Root skinning cost on CPU | Only unique root vertices are skinned |
