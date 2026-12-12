# VFX: design (ages_vfx)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **vfx**: a particle effects runtime in the style of UE 5.9's VFX system. Library `ages_vfx`, package `com.twest.ages.vfx`.

| Header | Who | What it is |
|---|---|---|
| `native/systems/vfx/include/ages/ages_vfx.h` | public ABI (our code, MIT) | Function table, effect blob layout, frame plan, the **GPU records** shared with HLSL |
| `native/systems/vfx/internal/ages/vfx_kernel.h` | internal seam (our code, MIT) | The CPU simulation kernel: We call it, We implement it in `epic/` |

Neither header has been compiled yet (written before the first build). our first step is the header check.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**. 170 files were read for this design.

---

## 0. Decisions at a glance

1. **Ship the analytic ("lightweight") emitter path first.** UE 5.9's `Stateless` emitters need no scripts: a fixed set of modules, and every particle is a pure function of (emitter seed, particle id, age). There is nothing to compile, the CPU and GPU paths give the same particles, hot-swap and replay are trivial, and the only saved state is a short list of spawn groups. This is milestone M1 and the whole of all parts.
2. **Stateful simulation is M2, with our own compiler and our own small VM.** UE's particle scripts are compiled by its editor (HLSL translator, then `VectorVMOptimizer`), so there is no authoring path to port. We define a typed node IR, compile it to bytecode (CPU) and HLSL (GPU), and run the bytecode on a VM written from scratch (MIT). `Runtime/VectorVM` is **not** ported: its value is tuned kernels for a bytecode we would not produce, and porting it would make our compiler depend on a derived opcode table. This is the one place the design departs from the scope row; the decision can be revisited after it after the M2 benchmark.
3. **A fixed record per module, no module graph, in M1.** An effect is a blob: header, one fixed-size POD record per emitter, bursts, curve tables. C# fills generated structs and copies them.
4. **The library is the CPU half; GPU resources are engine-owned.** Per frame it produces a plan: draw batches, spawn groups and per-batch constants. The engine either runs the compute kernel (GPU emitters) or calls the RANGE entry that writes particle records (CPU emitters).
5. **One particle record (96 B) for both paths**, so one set of draw shaders serves CPU and GPU emitters.
6. **Analytic emitters are local-space:** particles move with their instance, as in UE's lightweight emitters. World-space trails need M2.
7. **No UE names** in files, types or UI. UI wording: "effect", "emitter", "module", "analytic emitter", "simulated emitter".

---

## 1. Milestones

| M | Content |
|---|---|
| **M1** | Analytic emitters: rate and burst spawning with loops, lifetime, initial size/color/rotation, shape location, velocity (linear, cone, from point), gravity, acceleration, drag, wind, mass, color and size over life, size by speed, sprite rotation rate, flipbook; CPU and GPU simulation; sprite and mesh renderers; inspector, preview, hub entry; hot-swap |
| **M2** | Simulated emitters: persistent particle data (SoA, double-buffered), free-id list, node IR, compiler (IR → bytecode and HLSL), our VM, Graph Toolkit module editor, world-space spawn, kill and events |
| **M3** | Data channels (typed per-frame record streams written by gameplay or emitters and read by emitters), simulation stages and 2D/3D grids, neighbor query, ribbon renderer |
| **M4** | Collision (depth buffer, analytic planes/spheres, host raycast batches), mesh and skinned-mesh sampling, SDF sampling, curl-noise force, light and decal output, quality scaling by distance and budget |

---

## 2. Port map (UE 5.9 → AGES)

**PORT** algorithm ported into `epic/` (CPU) or `Shaders/EpicDerived/` (GPU), renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code instead. **SKIP** not used. Paths relative to `Engine/Plugins/FX/Niagara/` unless shown. Line counts are bytes ÷ 32.

### 2.1 M1: analytic emitters (about 20k lines in 100 source files, plus 25 shader files)

| UE source | Decision | Notes |
|---|---|---|
| `Shaders/Private/Stateless/NiagaraStatelessSimulationDefault.usf`, `Template/GenerateCS_{Pre,Post}Modules.ush` | **ADAPT** | Per-thread flow: find the spawn group, derive id and age, roll lifetime and probability, run modules in order, append the record with an atomic counter. Their component-offset output table becomes our fixed 96-byte record. |
| `Shaders/Shared/NiagaraStatelessDefinitions.h` | **PORT** | Seed layout: (call offset, emitter seed, particle id, module offset), with UE's constants. Module offsets must follow UE's module order so a module added later does not reshuffle other modules' randoms. |
| `Shaders/Private/Stateless/Modules/*InitializeParticle`, `*ShapeLocation`, `*SolveVelocitiesAndForces`, `*ScaleColor`, `*ScaleSpriteSize`, `*ScaleSpriteSizeBySpeed`, `*SpriteRotationRate`, `*ScaleMeshSize`, `*SubUVAnimation`, `*MeshRotationRate` `.ush` | **PORT** | The module math. Force solve: analytic integration with linear drag toward the terminal velocity `a/drag + wind`, and plain Newtonian motion when drag ≤ 1e-4; mass divides the acceleration but not gravity. |
| `Shaders/Private/Stateless/NiagaraStatelessCommon.ush`, `NiagaraStatelessDistribution.ush`, `Shaders/Shared/NiagaraStatelessBuiltDistribution.h` | **ADAPT** | Scale-and-bias random ranges and table lookups. Curves become our fixed 64-sample tables. |
| `Source/Niagara/Private/Stateless/NiagaraStatelessEmitterInstance.cpp` (spawn and loop parts: `InitSpawnInfos*`, `TickEmitterState`, `TickSpawnInfos`, `CropSpawnInfos`) | **ADAPT** | Per loop, each rate appends or extends a spawn group, carrying the fractional spawn time over; bursts add one group; a group is dropped when emitter age ≥ its end + lifetime max. Rate, probability and lifetime ranges are rolled per loop. |
| `Source/Niagara/Private/Stateless/Modules/*.cpp` (the modules above plus AddVelocity, Drag, GravityForce, AccelerationForce) | **ADAPT** | Only how editor parameters become the kernel's scale/bias constants, defaults and clamps. |
| `Source/Niagara/Private/Stateless/NiagaraStatelessParticleSimContext.cpp`, `NiagaraStatelessParticleSimExecData.cpp`, `Internal/Stateless/NiagaraStatelessParticleSimContext.h` | **ADAPT** | UE's CPU twin of the kernel: the reference for `vfx_kernel.h`. |
| `Private/Stateless/NiagaraStatelessDistribution.cpp`, `Public/Stateless/NiagaraStatelessDistribution.h` | **ADAPT** | Constant / uniform range / curve. Parameter bindings → our float4 instance parameters. |
| `NiagaraStateless{Emitter,EmitterData,EmitterTemplate,Module,ComputeManager,ShaderParameters*,SetShaderParameterContext,DrawDebugContext}`, `Expressions/*` | **SKIP** | UObject assets, module reflection, RHI and permutation plumbing, editor, expression trees. |
| `NiagaraStatelessNoiseLUT.cpp` (uses `NiagaraSimplexNoise.h`), the noise part of the force solve | **SKIP** (M4: OWN) | The simplex-noise code's origin is not checked. We write our own curl-noise table. |
| `NiagaraStatelessModule_{RotateAroundPoint,CameraOffset,DynamicMaterialParameters,LightAttributes,DecalAttributes,ApplyOwnerScaleToAttributes,CalculateAccurateVelocity,ScaleRibbonWidth,ScaleMeshSizeBySpeed,InitialMeshOrientation}` | **SKIP in M1** | RibbonWidth with M3, light/decal with M4. |
| `Engine/Shaders/Private/Random.ush` (`Rand4DPCG32`, included by the kernel) | **OWN** | Never ported (third-party notices, same rule as `sky`). We write PCG4D from the published paper (Jarzynski and Olano, 2020). |

### 2.2 Later milestones (read for design; not ported yet)

| UE source | Decision | Notes |
|---|---|---|
| `Engine/Source/Runtime/VectorVM` (15 files, about 10k lines) | **OWN** (M2) | See §0.2. |
| `Source/Niagara/Private/NiagaraDataSet*`, `NiagaraEmitterInstanceImpl.cpp`, `Shaders/Private/NiagaraEmitterInstanceShader.usf`, `NiagaraComputeFreeIDs.usf`, `Niagara{Draw,Dispatch}IndirectArgsGen.usf` | **ADAPT** (M2) | SoA particle buffers, spawn/update/kill passes, persistent ids, indirect args. |
| `Source/Niagara/*NiagaraDataChannel*`, `Shaders/Private/DataChannel/*` | **ADAPT** (M3) | Layouts and read/append/consume rules; UE's asset, island and handler layers are UObject-bound. |
| `Source/Niagara/Public/NiagaraSimulationStageBase.h`, grid and neighbor-query shaders | **ADAPT** (M3) | |
| `Shaders/Private/Ribbons/*`, `NiagaraRibbonVertexFactory.ush` | **ADAPT** (M3) | |
| `NiagaraSortKeyGen.usf`, `NiagaraSpriteVertexFactory.ush`, the `SpriteFacingAndAlignment` module | M1: **OWN** | Draw shaders are URP shaders written by us. Facing and alignment rules may be adapted into `EpicDerived/`. |

### 2.3 Left out entirely

| UE part | Why |
|---|---|
| `NiagaraEditor`, the HLSL translator, `NiagaraShader`'s compile pipeline, `VectorVMOptimizer` | Editor and toolchain code bound to UE's material and shader compiler; replaced by our M2 compiler |
| System/emitter/script UObjects, parameter stores, world manager, scalability managers, platform sets | Engine object layer; ours is the blob plus the world |
| `NiagaraVertexFactories`, renderer property classes | UE renderer plumbing; Unity draws procedurally |
| Data interfaces bound to UE (landscape, water, audio, physics asset, camera, GBuffer, virtual texture, SVT, async GPU ray tracing) | Each returns with a host adapter only if a milestone needs it |
| Sim cache, debug HUD, MovieScene tracks, Blueprint libraries, large-world-coordinate helpers | Not part of a runtime library, or Unity has its own |

No `.tps` file appears under the listed Niagara folders. The only third-party code met so far is behind `Random.ush` and possibly the simplex noise, both excluded.

---

## 3. Folders

```
native/systems/vfx/
  CMakeLists.txt                    A
  include/ages/ages_vfx.h           ours (public contract)
  internal/ages/vfx_kernel.h        ours (kernel seam, ours)
  src/                              A   plugin, effects, worlds, instances, plan, state
  epic/                             B   spawn.c, kernel.c, distributions.c (derived)
  tests/                            C
native/hosts/cli/scenarios_vfx.c    C
native/tests/headers/               C   vfx_headers_check.c, check_vfx_headers.sh
Packages/com.twest.ages.vfx/
  Runtime/Generated/AgesVfx.g.cs    D   (gen_bindings.py output)
  Runtime/                          D   effect asset, component, world, renderer
  Editor/                           D   inspectors, windows, menus
  ShaderLibrary/                    B   ages_vfx_records.hlsl, ages_vfx_random.hlsl, bindings (ours)
  Shaders/EpicDerived/              B   ported compute kernel and modules
  Shaders/Unity/                    D   draw shaders and the .compute adapter (ours)
  Samples~/VfxSample/               D
```

---

## 4. Data model

**Effect** (asset): an `ages_vfx_effect_blob_header` followed by `emitter_count` × `ages_vfx_emitter_desc`, then `ages_vfx_burst[]`, then curve samples (`float4[64]` per curve). Registered under a host-chosen `effect_id`; the library copies it. Blobs are untrusted: every offset, count, index, enum and float is validated.

**Emitter record:** spawn (rate range, probability, loop duration, count and delay), lifetime range, initialize (color range, size range, rotation range, mass, mesh scale), shape, velocity, forces, over-life curves, sprite facing, flipbook, renderer and material keys, sim target, `max_particles`, local bounds.

**World** (`ages_vfx_world`): the instances of one scene, a time, and the last frame's plan.

**Instance** (`ages_vfx_instance`): effect id, transform, seed, wind, 4 `float4` user parameters, play state. Library state per emitter: age, loop index, loop end, next particle id, fractional spawn carry, and up to `AGES_VFX_MAX_SPAWN_GROUPS` (32) spawn groups. If a 33rd group is needed the oldest is dropped (counted in `ages_vfx_world_info.dropped_groups`).

**Determinism:** same blob, seed and sequence of `dt` gives the same particles. Randoms come only from (seed, particle id, module, call).

---

## 5. C ABI

Full text in `ages_vfx.h`. Table `ages_vfx_api`:

| Group | Functions | Marking |
|---|---|---|
| Effects | `effect_register`, `effect_unregister`, `effect_info` | MAIN / MAIN / READ |
| Worlds | `world_create`, `world_destroy`, `world_info` | MAIN / MAIN / READ |
| Instances | `instance_create`, `instance_destroy`, `instances_update`, `instance_play`, `instance_info` | MAIN (info READ) |
| Frame | `world_step`, `world_batches` | MAIN / READ |
| Particles | `batch_simulate` | RANGE |

Frame pattern:
1. `instances_update` (batched transforms, wind, parameters).
2. `world_step(dt)`: advances every emitter, drops dead groups, builds the plan (one batch per live emitter instance, sorted by renderer then material key).
3. `world_batches`: copies out batches, spawn groups and constants.
4. GPU batches: the engine dispatches one thread per `batch.slot_count` and draws indirect from the append counter. CPU batches: N × `batch_simulate(batch, first, count)` over slot ranges; each call writes the alive particles of its range compactly into the host's view and returns how many.

No library threads, no callbacks, no ABI addition. `batch_simulate` allocates nothing.

---

## 6. State and hot-swap

Chunks: `VFXW` (worlds), `VFXI` (instances), `VFXE` (per-emitter state and spawn groups). Effects are host assets: the binding re-registers them before `state_load`. Particles are not saved, because they are recomputed from the groups, so a swap shows no pop. If an effect re-registered after a swap has a different emitter count or content hash, its instances restart.

---

## 7. Unity binding

- **Package** `com.twest.ages.vfx` (depends on `com.twest.ages`, `com.twest.ages.editor`, burst, collections, mathematics).
- **`VfxEffect` ScriptableObject** (`Assets/Create/AGES/VFX/Effect`): a list of emitters, each a list of modules matching the record. Cooked to the blob on save; `CookStatusView` shows size, hash and errors.
- **`VfxInstance` component** (`GameObject/AGES/VFX/Effect`): effect, seed, play on enable, looping override, user parameters.
- **World and renderer:** a hidden `VfxRunner` calls `world_step` from `LateUpdate` (also in Edit Mode); the world dispatches the GPU kernel immediately, uploads CPU particles from `batch_simulate`, and submits one draw per batch with `Graphics.RenderPrimitives` / `RenderPrimitivesIndirect` / `RenderMeshPrimitives` / `RenderMeshIndirect`. No renderer feature to set up: URP sorts and culls these draws itself. CPU batches over 1,024 slots run `batch_simulate` in a Burst `IJobParallelFor`; sorting within a batch is a follow-up.
- **Draw shaders:** URP unlit and simple-lit sprite and mesh shaders reading `StructuredBuffer<AgesVfxParticle>`: additive and alpha blend, soft particles, flipbook. Shader Graph support: a custom function node that returns the particle record.

### Editor tools (`docs/EDITOR-UX.md`)

| Tool | Content |
|---|---|
| `VfxEffect` inspector / **`Window/AGES/VFX/Effect Editor`** | Emitter columns with a module stack (add, remove, reorder where order is free, enable), curve and gradient fields baked to tables, search, undo, multi-edit, inline issues with fix buttons (no renderer, spawn rate 0, lifetime 0, `max_particles` too small for rate × lifetime) |
| Preview | A pane in the effect editor with play, pause, restart, scrub (`TimelineStrip`; scrubbing is exact because particles are analytic) |
| **`Window/AGES/VFX/Debugger`** | Live instances, emitters, groups, particle counts, step and simulate times (`PlotView`), library status chip |
| Scene view | Overlay with play controls; gizmos and handles for shapes and bounds |
| Samples | Fountain, explosion burst, mesh debris, flipbook smoke |

M2 adds a Graph Toolkit module graph (`.ages-vfxmodule`) whose nodes compile to the IR.

---

## 8. Dependencies

Only what is on `main`: `ages_core`, the loader, `scripts/gen_bindings.py`, `com.twest.ages`, `com.twest.ages.editor`, `ages_host_cli`. No other system library. `phys` or PhysX collision in M4 goes through the host. `sky` lighting of particles, if wanted, is a Unity-side hookup. VG stays untouched.

---

## 9. Tests and validator

**Native, ctest `ages_vfx_<name>`:**

| Test | Checks |
|---|---|
| `blob_validation`, `fuzz_blob` | Bad offsets, counts, NaNs, indices → error, never a crash; 10k mutated blobs |
| `spawn_rate` | Rate × time particles spawned, fractional carry across frames and loops, any `dt` split gives the same id set |
| `spawn_burst_loops` | Bursts per loop, loop count limit, loop delay, group removal at end + max lifetime |
| `solver_reference` | Drag and no-drag motion against closed form; continuity as drag → 0 |
| `shapes` | Every shape's points lie inside the shape |
| `determinism` | Same seed and steps → identical records; split RANGE calls = one call |
| `local_space` | Moving or rotating the instance moves particles rigidly |
| `state_roundtrip`, `fuzz_state` | Save/load gives identical next frames |
| `limits` | Group cap, `max_particles` cap, instance cap |

`scripts/test_native.sh` gains the `vfx` swaptest (`ages_host_cli`, scenario `vfx`, observation hash over plans and CPU particles).

**GPU parity and Unity:** the validator `Ages.Vfx.Editor.VfxValidator.Run` (batch mode) cooks the sample effects, loads the library, steps 120 frames, compares CPU records with a GPU readback of the same batch (positions within 1e-3 units, same id set), renders one frame to a texture and checks it is not empty, runs a hot-swap mid-effect, and logs `AGES-PASS`/`AGES-FAIL` per item.

---

## 10. Risks and open questions

1. **Product value overlaps Unity** (VFX Graph, Shuriken). M1 offers deterministic, scrubbable, replayable, zero-state effects, CPU/GPU parity and an engine-neutral core. The larger value (data channels, sim stages) is M2/M3 work.
2. **Own VM instead of VectorVM** (§0.2): decide for good after an M2 benchmark.
3. **CPU/GPU float differences:** parity is within tolerance, not bit-exact. Spawn bookkeeping and CPU particles are deterministic.
4. **Transparency sorting** is by batch only in M1; per-particle sorting arrives with M2's GPU sort.
5. **Patents:** no freedom-to-operate check has been done for this system; SCOPE-ALL lists none known.
