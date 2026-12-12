# Character movement and prediction: design (ages_move)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system `move`. The contracts are committed and compile-checked:

| Header | Licence | What it is |
|---|---|---|
| `native/systems/move/include/ages/ages_move.h` | AGES (our own) | Handles, worlds, characters, inputs, commands, bodies, the query round, events, presentation, prediction and net entry points, the function table |
| `native/systems/move/epic/include/ages/epic/ages_move_defs.h` | UE EULA (derived) | Settings and parameter structs that mirror 5.9 field for field: shared and stance settings, the four mode settings, eight layered moves, three instant effects, the stance modifier |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_move_headers.sh` (gcc, clang, MinGW; C11 and C++17; `-Wpedantic -Wpadded -Werror`). When `scripts/gen_bindings.py` is present, the script also parses both headers with the generator's own grammar (`native/tests/headers/parse_move_headers.py`), writes the C# it would generate, and compiles and runs its layout dump. Result at this commit: `AGES-PASS move headers` (43 structs, 739 layout entries).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched through a local copy of the source (`Engine/Plugins/Experimental/Mover/Source/Mover`, 214 files; `Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction`, 52 files). Neither module has a `.tps` file or links third-party code.

---

## 0. Decisions at a glance

1. **One library, `ages_move`** (system name `move`), with the ported simulation in `epic/` and our own runtime (worlds, query rounds, history, state, net framing) in `src/`. The binary is EULA-covered as a whole.
2. **Port the 5.9 "async" mode family.** 5.9 has two versions of each mode: the classic ones move a scene component as they go; `AsyncWalkingMode`, `AsyncFallingMode`, `AsyncFlyingMode` and `AsyncNavWalkingMode` compute on a location value and only query the world (`UAsyncMovementUtils::TestDepenetratingMove`, `UGroundMovementUtils::TestMoveToStepOver`, `TestGroundedMoveAlongHitSurface`). That is exactly the shape a library needs, so we port those and use the classic modes only as references.
3. **Collision queries go through the host in rounds, with speculation (§5.3).** Every step re-runs a character's whole tick from its start state. Answered queries return their real result; a new query is emitted and the run continues on a speculated result, so one round emits most of the chain. Ported code stays sequential (no unwinding, no coroutines), and the result depends only on real answers. A native **query provider** (the AGES `phys` system) can answer in-library instead, with no host round.
4. **Rollback-ready by construction.** The full simulation state per tick (sync state, blackboard, layered moves, modifiers, queued commands) is a fixed-size POD kept in a history ring with the inputs, commands and dynamic-body poses of that tick. Re-simulation is the same tick loop driven from history, so it is bit-identical given the same query answers.
5. **Prediction ports the network prediction plugin's rules, not its replication.** Fixed tick; reconcile compare (`FMoverDefaultSyncState::ShouldReconcile`); "everyone rolls back to the earliest correction, corrections are injected when the re-simulation reaches their tick" (`TFixedRollbackService`); remote-input fault buffering (`TRemoteInputService`); fixed-tick smoothing and proxy interpolation. Transport is the host's (NGO adapter, milestone 3).
6. **No ABI addition is needed.** All per-character work runs in RANGE phases (`step_range`, `resolve_range`, `present_range`); MAIN calls only copy. The proposed host `parallel_for` in the plugin context is not required by this system (§6).
7. **Axis- and unit-neutral.** Mover is already written against a gravity-derived up direction; the remaining sites (`FVector::UpVector/ForwardVector`, `FRotator` pitch/yaw/roll, centimetre literals) are rewritten to `ages_space` and units (§8).
8. **Names:** `move`, `ages_move_*`, `Ages.Move`, `AgesMotionWorld`, `AgesCharacterMotor`. "Mover" never appears in our names; "Mover-style" in docs only.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | **Spike**: runtime core, query rounds with both speculation policies, walking + falling + floor finding + step-over + slide ported, toy collision world in `ages_host_cli` (header-only `move_toyworld.h`); measure rounds on flat ground, 30°/44° slopes, 20/35/45 cm stairs, a ledge and a moving platform |
| M2 | All modes (walking, falling, flying, nav walking), the 8 layered moves, 3 instant effects, stance modifier, jump/crouch handling, dynamic bases, character-vs-character collision, state save/load and hot-swap; Unity package and test level (stairs, slopes, moving platforms, a hot-swap mid-jump) |
| M3 | Prediction: history, reconcile, re-simulation, remote-input buffers, net packing, proxy interpolation, correction smoothing; CLI loopback test; NGO adapter and a two-client test at 150 ms latency without visible snapping |
| M4 | Swimming (needs `water`); the physics backend through `phys` queries (and later `ChaosMover`-style physics characters, `SCOPE-ALL` §4.1) |

Out of scope: `MoverComponent`/`CharacterMoverComponent` UObject glue (read for defaults and the jump/crouch rule only), Blueprint wrappers and thunks, `Debug`, `ChaosVisualDebugger`, `MoverExamples`, `MotionWarpingMoverAdapter`, `MoverPoseSearchTrajectoryPredictor` (the animation tracks hook these later), the montage callback proxy, UE replication proxies and NetSerializers, and `KinematicActorSimulation`.

---

## 2. Port map (UE 5.9 → AGES)

Legend: **PORT** (algorithm and layout into `epic/`, renamed, UObject removed), **ADAPT** (ported but restructured), **OWN** (our code replaces it), **ENGINE** (Unity binding), **SKIP**. Paths are under `Engine/Plugins/Experimental/Mover/Source/Mover/` unless they start with `NP/` (= `Engine/Plugins/Runtime/NetworkPrediction/Source/NetworkPrediction/`). Line counts are of the `.cpp`.

### 2.1 Move library (`epic/lib/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Private/MoveLibrary/MovementUtils.cpp` (+ `.h`, `MovementUtilsTypes.*`) | 1039 | **ADAPT** | Velocity integration (`ComputeVelocity`, friction, braking), `ComputeSlideDelta`, `ComputeTwoWallAdjustedDelta`, `ComputePenetrationAdjustment`, angular velocity helpers (`ComputeAngularVelocityDegrees`, `ApplyAngularVelocityToQuat`), `ApplyGravityToOrientationIntent`, `ComputeDirectionIntent`, `FProposedMove`. Component-moving variants (`TrySafeMoveUpdatedComponent`) are dropped; `FindTeleportSpot` becomes overlap queries. 32 axis sites (FRotator) |
| `Private/MoveLibrary/AsyncMovementUtils.cpp` | 418 | **PORT** | `TestDepenetratingMove`, `TestSlidingMoveAlongHitSurface`, `FindMoveToResolveInitialPenetration_Internal`, `TestMoveComponent_Internal` (multi-hit selection, `ShouldIgnoreHitResult`, `PullBackHit`). The world sweep becomes a `sweep_capsule` query |
| `Private/MoveLibrary/FloorQueryUtils.cpp` | 376 | **PORT** | `FindFloor`, `ComputeFloorDist` (shrunk capsule, edge reject, line trace), perch sweep, flat-base box sweeps (45° then 0° about up), `IsHitSurfaceWalkable` (per-hit slope override), `IsWithinEdgeTolerance`. Constants 1.9/2.4/0.15 cm → units |
| `Private/MoveLibrary/GroundMovementUtils.cpp` | 1100 | **PORT** (Test* half) | `ComputeControlledGroundMove`, `TestMoveToStepOver`, `TestGroundedMoveAlongHitSurface`, `TestMoveToAdjustToFloor`, `TestMoveToKeepMinHeightAboveFloor`, `ComputeDeflectedMoveOntoRamp`, `CanStepUpOnHitSurface`. The `TryMoveTo*` half (component moves) is read for parity only |
| `Private/MoveLibrary/AirMovementUtils.cpp` | 251 | **PORT** | Air control, falling velocity, landing tests |
| `Private/MoveLibrary/BasedMovementUtils.cpp` | 666 | **ADAPT** | `FRelativeBaseInfo`, applying base movement, base velocity at a point. Components → registered dynamic bodies with per-tick poses (§4.5) |
| `Private/MoveLibrary/ConstrainedMoveUtils.cpp` | 72 | **PORT** | Planar constraint |
| `Private/MoveLibrary/MovementMixer.cpp` | 182 | **PORT** | Priority/start-time mixing of layered moves and the mode's move, 4 mix modes |
| `Private/MoveLibrary/NavMovementUtils.cpp`, `WaterMovementUtils.cpp` | 50+? | **PORT** / M4 | Nav helpers; water later |
| `Private/MoveLibrary/RollbackBlackboard.cpp`, `MoverBlackboard.cpp`, `RollbackCircularBuffer.h` | 516+ | **OWN** (read for semantics) | Replaced by a fixed blackboard struct inside the per-tick state (last floor result, last dynamic base, time since supported, last mode change). It is rolled back exactly with the rest of the state, which is stricter than 5.9 (where some entries survive a rollback). Recorded deviation |
| `MovementRecord*`, `ModularMovement`, `MoverGameplayTagUtils`, `PlayMoverMontageCallbackProxy`, `TrajectorySampleInfo` | — | **SKIP** / **OWN** | The movement record's "relevant velocity" logic is ported inline where the modes use it |

### 2.2 Simulation and state machine (`epic/sim/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Private/MovementModeStateMachine.cpp` `OnSimulationTick` | 1393 | **ADAPT** | The substep loop: queued effects and moves, cancellations by tag, modifier start/stop, layered-move generation and mixing, mode `GenerateMove`, transitions, `SimulationTick`, refunded time, `MaxTimesToRefundSubstep`, deferred removal of finished moves on a fully refunded substep, `AdvanceToNextMode`, post-movement callbacks. The game-thread intake queues become our per-tick command list |
| `Private/MoverSimulation.cpp`, `MoverSimulationTypes.cpp`, `MoverDataModelTypes.cpp`, `MoverTypes.cpp` | 1126+228+603+768 | **ADAPT** | Tick entry, time step (ms floats as in 5.9), `FMoverDefaultSyncState` → `ages_move_sync_state`, `FCharacterDefaultInputs` → `ages_move_input` (incl. `Decay`), `ShouldReconcile` (per-axis 5 cm, base space), `Interpolate` |
| `Private/MovementMode.cpp`, `MovementModeTransition.cpp` | 160+? | **ADAPT** | Mode base, tags per mode, immediate transitions → `AGES_MOVE_CMD_SET_MODE` |
| `Private/LayeredMove.cpp`, `LayeredMoveBase.cpp`, `LayeredMoveGroup.cpp` | 684+523+466 | **ADAPT** | Duration, start time, finish-velocity settings, residual velocity and clamping, group flush/activate. 5.9's two move APIs (legacy `FLayeredMoveBase` structs and instanced `ULayeredMoveLogic`) collapse to one switch on kind |
| `Private/MovementModifier.cpp`, `MovementModifierLogic.cpp` | 622+1187 | **ADAPT** | Modifier lifetime, handles, tag cancellation, pre/post-movement; instanced logic objects → switch on kind |
| `Private/InstantMovementEffect.cpp` | — | **ADAPT** | Effect queue |
| `Private/DefaultMovementSet/CharacterMoverComponent.cpp` (`OnMoverPreSimulationTick`, `Jump`, `CanActorJump`, crouch) | 412 | **ADAPT** (rule only) | Jump on just-pressed when on ground; crouch from input. Crouch intent becomes an input flag, so it is predicted and sent (in 5.9 it is local and not replicated). Recorded deviation |

### 2.3 Default movement set (`epic/modes/`, `epic/moves/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Modes/AsyncWalkingMode.cpp` | 461 | **PORT** | Primary walking mode. `WalkingMode.cpp` (434) is the parity reference |
| `Modes/AsyncFallingMode.cpp` | 421 | **PORT** | Terminal speeds, air control, landing (`ProcessLanded`), vertical cancel |
| `Modes/AsyncFlyingMode.cpp` | 178 | **PORT** | |
| `Modes/AsyncNavWalkingMode.cpp` | 691 | **PORT** | Nav floor via `NAV_PROJECT` queries; geometry projection via line queries |
| `Modes/SwimmingMode.cpp` | 199 | M4 | Needs water volumes |
| `Modes/Simple*`, `SmoothWalking*`, `SimpleSpring*` | ~700 | later | Newer modular modes, not in the default set |
| `LayeredMoves/BasicLayeredMoves.cpp`, `LaunchMove.cpp`, `MultiJumpLayeredMove.cpp` | 857+120+172 | **PORT** | Linear velocity, jump impulse over duration, jump-to, move-to (+dynamic), radial impulse, launch, multi-jump. UE curves → baked set curves |
| `LayeredMoves/AnimRootMotion*.cpp`, `RootMotionAttributeLayeredMove.cpp`, `MontageStateProvider.cpp` | ~900 | **ADAPT** | One `ROOT_MOTION` move fed by input root motion (the host samples animation); the "skip vertical root motion" tag rule (`ExcludeVerticalFromAnimRootMotionOverride`) is kept |
| `LayeredMoves/AnimRootMotionWarpingTypes.cpp`, `TransformTrajectory*` | — | later | With the animation motion-warping track |
| `InstantMovementEffects/BasicInstantMovementEffects.cpp`, `VelocityEffects.cpp` | 398+? | **PORT** | Teleport (overlap-checked, async variant), jump impulse, apply velocity, modifier finish velocity |
| `MovementModifiers/StanceModifier.cpp`, `InstancedStanceModifier.cpp` | 294+268 | **ADAPT** | Capsule resize with an `OVERLAP` query to stand up, crouch speed/accel |
| Other modifiers (`Launch`, `JumpTo`, `MoveTo`, `MultiJump`, `RadialImpulse`, `LinearVelocity`, `JumpImpulseOverDuration`, `RootMotionAttribute`, `AnimRootMotion`, `TransformTrajectory`) | ~1.5k | **SKIP** (duplicates) | 5.9 re-implements each layered move as a "move-proposing" instanced modifier. Same maths; we keep one path (layered moves) |
| `Settings/CommonLegacyMovementSettings.h`, `StanceSettings.h`, mode headers | — | **PORT** (as data) | `ages_move_defs.h` |

### 2.4 Network prediction (`epic/np/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `NP/Public/Services/NetworkPredictionService_Rollback.inl` | 345 | **ADAPT** | Fixed-tick `QueryRollback` (earliest diverged frame wins, every instance rolls back), `ApplyCorrection` at the frame the re-simulation reaches |
| `NP/Public/Services/NetworkPredictionService_Input.inl` | 193 | **PORT** | Remote input buffer: start in fault, fault limit 2, grows to `MaximumRemoteInputFaultLimit` 6, overflow drop |
| `NP/Public/Services/NetworkPredictionService_Smooth.inl` | 196 | **PORT** | Fixed-tick smoothing between the last two frames |
| `NP/Public/Services/NetworkPredictionService_Interpolate.inl` | 603 | **ADAPT** | Simulated-proxy interpolation with a 100 ms buffer |
| `NP/Public/NetworkPredictionSettings.h`, `NetworkPredictionTickState.h`, `NetworkPredictionBuffer.h`, `Private/NetworkPredictionWorldManager.cpp` (fixed-tick advance and offsets) | ~1.4k | **ADAPT** | Frame/offset bookkeeping, input send count 6 |
| Replication proxies, `NetworkPredictionNetSerializers`, `ReplicatedManager`, cues, trace, `Driver`/`ModelDef` templates | ~4k | **SKIP** | UE replication and type plumbing |
| `Mover/Private/Backends/MoverNetworkPredictionLiaison.cpp`, `MoverStandaloneLiaison.cpp` | 497+682 | read | How the sim attaches to a backend (`RestoreFrame`, `bIsResimulating`, first-resim-frame flag) |
| Quantization in `FMoverDefaultSyncState::NetSerialize` | — | **ADAPT** | Location 0.01 cm (`SerializePackedVector<100,30>`), velocity 0.1 cm/s, intent, compressed rotator → host units; our own byte layout |

---

## 3. Library and folders

```
native/systems/move/
  include/ages/ages_move.h                  API (ours, our code)
  epic/include/ages/epic/ages_move_defs.h   settings and params (ours, derived)
  epic/lib/       ported move library utils (B)
  epic/sim/       state machine substep loop, mixer, moves, modifiers, effects (B)
  epic/modes/     walking, falling, flying, nav walking (B)
  epic/np/        reconcile selection, remote input buffer, smoothing, interpolation (C)
  src/            plugin glue, pools, set cook/validate, tick orchestration, query journal
                  and speculation, character-vs-character sweeps, history ring, commands,
                  events, presentation, state save/load (A)
  src/sim/sim_api.hpp   internal C++ contract between src/ and epic/ (A, committed first)
  src/net/        net packing, net_receive, resim_begin glue (C)
  tests/          core_* (A), sim_* (B), net_* (C), contract_check.c (ours)
  CMakeLists.txt  ages_add_system(move ...) (A)
native/hosts/cli/scenarios_move.c, move_toyworld.h (A); scenarios_move_net.c (C)
```

- `ages_add_system` already compiles everything under `epic/`. `epic/include` is added as a PRIVATE include directory of `ages_move_obj` (A's CMake).
- `src/` may include `epic/` headers (the system's own); public headers never do. `epic/` code calls `src/sim/sim_api.hpp` (our own API, like `ages_core`).
- Internal namespaces: `ages::move` (ours), `ages::move::sim` (ported). Ported classes are renamed (`UAsyncWalkingMode` → `ages::move::sim::WalkingMode`, `FFloorCheckResult` → `FloorResult`); no `F`/`U`/`A` prefixes, no virtuals (mode/move/modifier dispatch is a `switch` on kind, as in the animation design).
- Maths: `sim_api.hpp` provides `Vec3`, `Quat` with **UE `FQuat` multiplication semantics** (`a * b` applies b then a; Hamilton product), `Space`, `Units`, and trig from `ages/core/dmath.hpp`.

---

## 4. Data model

### 4.1 Movement sets (assets)

- Built with `set_cook(desc, writer)` from `ages_move_set_desc`: up to 16 modes (name id, kind, settings pointer, extra tags), shared settings, stance settings and up to 64 baked curves. The blob format is internal and versioned; `asset_register` validates it fully (untrusted, fuzzed). Ids are host-chosen; Unity derives them from the asset GUID (FNV-1a-64).
- Mode references between settings (walking's `air_mode`, launch's `force_mode`) are name ids, resolved to mode slots at register time. A missing reference fails with `AGES_ERR_NOT_FOUND`.
- Curves: UE `UCurveFloat`/`UCurveVector` become host-baked sample tables (linear interpolation, clamped), referenced by id. Unity bakes `AnimationCurve`s at cook time.
- `settings_default(kind, out)` fills any settings struct with the 5.9 defaults converted to host units, so every binding shows the same defaults.

### 4.2 Characters and their per-tick state

- `character_create`: set id, capsule (radius, half height including caps; position = capsule centre), role, flags, initial pose/velocity/mode, channel (host collision filter echoed in every query), gravity (zero → `-space.up · 9.81 m/s²`), optional planar constraint.
- "Up" for a character is `-normalize(gravity)`, as in 5.9 (`GetUpDirection`), so custom gravity works.
- **Full state** (`epic/sim` owns its definition, fixed size, no pointers): sync state (`ages_move_sync_state`), blackboard (last floor, last dynamic base, time since supported, last mode change), active layered moves (≤8, with kind, id, params, start time and per-kind runtime data such as multi-jump counters), modifiers (≤8), queued mode request, stance, residual velocity settings, next ids. `src/` stores it by value (`sizeof` known at compile time) in the current slot and in history.
- Sync-state flags summarise mode tags (on ground, in air, crouched) for animation and gameplay.

### 4.3 Inputs, commands, events

- `ages_move_input` = ported `FCharacterDefaultInputs` (move input and type, orientation intent, control rotation, jump pressed/just pressed, suggested mode, movement base) plus **crouch intent** and **root motion** for the tick. Everything the sim reads is input or state, so prediction and re-simulation need nothing else.
- Commands (layered move, instant effect, add/cancel modifier, cancel by tag, set mode) carry a target tick. They are applied at the start of that tick and recorded in that tick's history slot; re-simulation re-applies them. This replaces 5.9's issuance/execution scheduling and `RollBackQueued*`.
- Events per tick per character (≤8): mode changed, impact, layered move ended, modifier ended, teleport succeeded/failed, jumped, stance changed, query budget exceeded, corrected. Events raised during re-simulation carry `AGES_MOVE_EVENTF_RESIM` (5.9's `bReEmitOnResim` idea; hosts usually ignore them).

### 4.4 Tags

Mode kinds imply 5.9's tags (`IsOnGround`, `IsInAir`, `IsFalling`, `IsFlying`, `IsNavWalking`, `IsCrouching`, `SkipAnimRootMotion`, `SkipVerticalAnimRootMotion`), defined with neutral ids (`ages_tag_id("Move.IsOnGround")` etc.). Moves and modifiers may carry one tag for cancellation. Parent matching uses the world's tag hierarchy (`tags_define`, same rules as `sobj`, through `native/epic/tags/tag_match.hpp` and `ages::TagTable`).

### 4.5 Dynamic bodies (moving platforms)

A host object characters can stand on: registered implicitly by `bodies_write(world, tick, poses)`. Each tick's poses are kept in history. Hits name bodies by host id (`AGES_MOVE_HIT_DYNAMIC_BODY`). Based movement (5.9 `BasedMovementUtils`) uses the body's pose at the tick, so a re-simulated tick sees the platform where it was; `body_pose_at` lets the binding put colliders back there before running re-simulated queries.

---

## 5. The C ABI

ARCHITECTURE §2–§4 and the existing pattern: one exported `ages_plugin_get`, `ages_move_api` (30 functions) starting with `size, version`, handles from `AGES_DEFINE_HANDLE` (ids survive hot-swap), MAIN/READ/RANGE marked per function, extensible structs with `size, version`, hot-path arrays without headers (versioned by API minor). Settings and params cross as pointers to `ages_move_defs.h` structs, which start with their own `size, version`, so the public header never includes the derived one.

### 5.1 Functions

| Group | Functions | Mark |
|---|---|---|
| Assets | `settings_default`, `set_cook` (ANY); `asset_register`, `asset_unregister` | MAIN |
| Worlds | `world_create`, `world_destroy`, `tags_define`, `world_set_query_provider`; `world_stats` | MAIN; READ |
| Characters | `character_create`, `character_destroy`, `character_set_capsule`, `character_set_state`; `characters_list`, `character_tags` | MAIN; READ |
| Per-tick input | `inputs_write`, `commands_queue` (returns move/modifier ids), `bodies_write` | MAIN |
| Tick | `tick_begin`, `tick_end`; `step_range`, `resolve_range` | MAIN; RANGE |
| Output | `sync_states`, `history_read`, `body_pose_at`; `present_range` | READ; RANGE |
| Prediction (M3) | `net_pack_inputs`, `net_pack_state`; `net_receive`, `resim_begin` | READ; MAIN |

### 5.2 One fixed tick

```
inputs_write(...); commands_queue(...); bodies_write(world, T, poses)        MAIN
tick_begin(world, T, 0, &n)                                                 MAIN
for round = 0 .. max_query_rounds-1:
    q = step_range(world, round, [0,n) split into jobs) -> queries (packed)  RANGE
    if q == 0: break
    host runs the queries in batches -> results[i] for queries[i]
    resolve_range(world, queries, results, [0,q) split into jobs)           RANGE
tick_end(world, events, &e)                                                  MAIN
present_range(world, alpha, frame_seconds) each render frame                RANGE
```

### 5.3 Query rounds, journal and speculation

**Why rounds.** 5.9 sweeps synchronously inside the move, and every next query depends on the previous answer (move sweep → ramp deflection → step-over: up, forward, down sweeps and a floor find → slide: one or two sweeps → final floor find: one or two box sweeps, edge reject, line trace → height adjust). Measured on the 5.9 walking path, a flat-ground tick is 2–3 dependent queries and a stair step 6–10. Unity's queries are main-thread or job-batched only, and a RANGE call can't call back. So the library asks, the host answers in batches, and the library continues.

**How a round works** (all in `src/`, our own design):
1. Each character has a **journal** for the tick: up to 128 entries of (request, result, answered flag).
2. `step_range` re-runs the character's whole tick from the start state. Each query the ported code makes takes the next journal slot:
   - if the slot holds the same request (byte-equal) with an answer, the real result is returned;
   - otherwise the request is stored in that slot, emitted (up to 16 per character per round), and the code continues with a **speculated** result.
3. A run that consumed no speculated result is **final**: its output state, events and history entry are staged for `tick_end`. Later rounds skip the character.
4. `resolve_range` copies `results[i]` into the journal slot named by `queries[i].character_index` and `.slot`. Different slots of one character are distinct memory, so any range split is job-safe.
5. Speculation policies: `PREVIOUS_TICK` (the default: the same slot's result from the previous tick, moved by the change in start point) or `CLEAR` (sweeps hit nothing, overlaps clear). `CLEAR` repeats the same guesses every tick, so a character whose tick needs more than the budget never finishes it. With `PREVIOUS_TICK`, a character walking on unchanged ground emits its whole chain in round 0 and finishes in round 1 (one host batch).
6. **Budget.** `max_query_rounds` (default 16, ≤32). A character still not final at `tick_end` keeps its start state and raises `QUERY_BUDGET`; the answers it got seed the next tick's `PREVIOUS_TICK` guesses. The same answers and guesses give the same rounds.
7. **Invariance.** The final result depends only on start state, input, commands and real answers. A test runs the same scenario with both policies, with the provider, and with range splits of 1, 7 and 64, and requires identical state blobs.
8. **Provider path.** With a native provider attached (`world_set_query_provider`), `step_range` answers each emitted query through it and repeats internally until final; the host's loop sees zero queries after round 0.

**Hit selection stays ported.** The host returns raw hits (every initial overlap with normal and depth, then the first blocking hit, ≤4, sorted by time). The library applies 5.9's `ShouldIgnoreHitResult`, most-opposed-overlap choice, `PullBackHit` and walkable tests. The host never reimplements Epic rules.

**Character-vs-character** (`AGES_MOVE_WORLD_CHARACTER_COLLISION`): characters' capsules at tick start are swept against in-library (our own capsule-capsule maths) and merged into each sweep result. The host excludes character colliders from its queries. This makes character collision deterministic and correct under re-simulation.

**Spike rule .** If `PREVIOUS_TICK` still needs more than ~4 host batches per tick on typical stairs and slopes, the default for Unity becomes the provider path through `phys` (§14 risk 1).

### 5.4 Versioning

API 1.0 (`AGES_MOVE_API_MAJOR/MINOR`); `ages_move_defs.h` structs carry `AGES_MOVE_DEFS_VERSION` and grow by appending fields; the set blob has its own version (migrated on register); the state blob uses per-chunk versions (§7). New mode, move, effect or modifier kinds are minor additions; a library refusing an unknown kind returns `AGES_ERR_UNSUPPORTED`.

---

## 6. Threading

- Libraries own no threads. `step_range` (over characters), `resolve_range` (over queries) and `present_range` (over characters) are job-safe; they read shared data (sets, world tick data, other characters' tick-start capsules) and write only their items' slices and the caller's views.
- **No allocation on RANGE paths.** Journals, staging slots and per-character scratch are allocated at `character_create`/`world_create` (MAIN).
- **No ABI addition.** The decided pattern (a host `parallel_for` in the plugin context for parallel work inside a MAIN call) is not needed here: every per-character phase is RANGE, and re-simulation reuses the same RANGE phases tick by tick because queries need the host. `ages_host_api.parallel_for` (offline) is unused.
- The query provider is called from RANGE; it must be thread-safe and must not call into an engine (it is meant for native backends such as `phys`).
- Determinism: dmath trig, `-ffp-contract=off`, no fast-math, iteration in dense creation order, character-vs-character from tick-start capsules (order-independent), no hash-order iteration. `AGES_CAP_DETERMINISTIC` is set only after the Linux/Windows blob comparison (ARCHITECTURE §4).

---

## 7. Hot-swap and state

Swap sequence as in ARCHITECTURE §3. `state_save` returns `AGES_ERR_STATE` between `tick_begin` and `tick_end` (the binding swaps only at a frame boundary, never mid-round). Sets are re-registered by the host under the same ids before `state_load`.

| Chunk | Required | Content |
|---|---|---|
| `MVWD` | yes | per world: desc, last tick, resim cursor, stats, tag hierarchy, body registry and body pose history |
| `MVCH` | yes | per character: handle id, desc copy, full state (§4.2), previous/last presented transforms and correction offset, queued commands for future ticks, next ids, previous tick's journal (for `PREVIOUS_TICK`) |
| `MVHI` | yes | per character history ring: per tick the start full state, input, applied commands, consumed remote-input tick. A swap keeps prediction history  |
| `MVNT` | no | net: remote-input buffers and fault state, proxy interpolation samples, pending corrections. Missing → networking state starts empty |

- Full-state structs are versioned by `epic/sim`'s `kSimStateVersion`; a new library migrates older chunk versions on load.
- Round trip: save → load into a fresh context → save is byte-identical; a run swapped every 50 ticks matches an unswapped run bit for bit (`ages_host_cli swaptest move`).
- History memory: ~(state ≈ 0.7 KB + input 96 B + commands) per tick per character. A standalone world can use `history_capacity` 2; a networked world at 60 Hz with 250 ms of rollback needs 16–32.

---

## 8. Axis and unit rules for ported code (enforced)

UE is Z-up, X-forward, left-handed, centimetres; Mover itself mostly uses a gravity-derived `UpDirection`, which helps. Measured assumption sites in the files to port: `FRotator`/`UpVector`/`ForwardVector`/`.Z`/Euler uses ≈ 80 (MovementUtils 32, BasedMovementUtils 9, BasicLayeredMoves 8, each async mode 4–5, effects 4, floor utils 3), and literal constants ≈ 115 (many unitless).

1. Every axis use goes through `sim::Space`: the character's `up()` (from gravity), `space.forward/right`, `vertical(v)`, `horizontal(v)`, `make_frame(forward, up)` (replaces `FRotationMatrix::MakeFromZX/XZ`), `yaw_about_up`. `FVector::ForwardVector` in `MakeFromZX(Up, ForwardVector)` becomes `space.forward`.
2. **Orientation is a quaternion** in host space (header comment in `ages_move.h`). `FRotator` pitch/yaw/roll logic (`ApplyGravityToOrientationIntent`, `ToOrientationRotator`, `bShouldRemainVertical`) is rewritten as "keep yaw about up, zero pitch and roll relative to up". Angular velocity is a rotation vector in rad/s, applied as `orientation * exp(w·dt)` (5.9's `ApplyAngularVelocityToQuat` order).
3. **Units:** each cm literal becomes `units.cm(x) = x · 0.01 / meters_per_unit`: `MIN_FLOOR_DIST` 1.9, `MAX_FLOOR_DIST` 2.4, `SWEEP_EDGE_REJECT_DISTANCE` 0.15, `PullBackHit` 0.1, penetration pop-out 2.4, `SMALL_MOVE_DISTANCE`, reconcile tolerance 5, quantization steps, and every settings default (`settings_default`). Degree literals and settings (turning rate) become radians.
4. **Handedness:** quaternion and cross-product maths is handedness-agnostic; code deriving a third axis uses `space.right`, never `cross(up, forward)`. The flat-base box's 45° turn is about `up`.
5. **Grep gate:** `scripts/check_move_axes.sh` (B owns it; `test_native.sh` runs it) fails on `.x/.y/.z` component reads or literal axis vectors in `native/systems/move/epic/**` unless the line carries `// AGES-AXIS-OK: <reason>`.
6. **Space-invariance test** (`tests/sim_space_invariance.cpp`): walking, stairs, slopes, falling, a launch and a platform ride run in three host spaces (UE-like Z-up LH cm; Unity-like Y-up LH m; Godot-like Y-up RH m) with a mapped toy world; mapped-back outputs agree within 1e-4 relative.

---

## 9. Prediction and networking (milestone 3)

Ported rules (§2.4), our own framing:
- **Ticks.** Every peer runs the same fixed `tick_seconds`. The server's tick numbers are authoritative; a predicting client runs ahead (NGO `LocalTime` vs `ServerTime`). The library stores, per server tick, which client input tick the server consumed, and puts it in the owner's state packet, so the client maps a correction to its own tick (5.9's frame offset).
- **Client (AUTONOMOUS):** writes its input each tick, sends `net_pack_inputs` (the last 6 inputs, NP's `FixedTickInputSendCount`), predicts. `net_receive(state packets)` compares the server state with its history at that tick (`ShouldReconcile`: per-axis 5 cm, or a different base or mode). A divergence stores the correction and returns `resim_from`; the earliest one in a batch wins and **all** characters roll back (NP fixed-tick rule). The host calls `resim_begin(from)` and then runs `tick_begin(RESIM)…tick_end` up to the present, restoring dynamic-body colliders with `body_pose_at`. Corrections for later ticks are injected as the re-simulation reaches them.
- **Server (AUTHORITY):** `net_receive(input packets)` feeds the remote-input buffer (starts in fault, waits for 2 inputs, limit grows to 6 on starvation, drops on overflow); `tick_begin` consumes one input per tick, or repeats the last one (decayed with `FCharacterDefaultInputs::Decay`) while faulted. `net_pack_state(OWNER|PROXY)` after `tick_end`.
- **Others (SIMULATED):** state packets go to an interpolation buffer (100 ms); `present_range` renders them delayed (NP interpolate service). Forward-predicted proxies are a later option.
- **Smoothing:** `present_range` interpolates the last two ticks by `alpha` (NP smooth service). After a correction, the difference between what was shown and the corrected pose becomes an offset that decays with a half-life (default 0.1 s; our own addition), so a reconcile never snaps visibly.
- **Packing:** our own byte layout with 5.9's quantization (location 0.01 cm, velocity 0.1 cm/s, scaled to host units; compressed rotation). The OWNER packet carries the full state needed for an exact re-simulation (sync state, blackboard essentials, layered moves, modifiers); PROXY carries pose, velocity, mode and stance.
- **Shared with the ability system:** NGO adapter structure (one batched RPC per direction per frame, `LoopbackNet` with latency/jitter/loss for tests). Proposal: a shared `com.twest.ages.netcode` base package (clock mapping, `LoopbackNet`, batching) under both `com.twest.ages.ability.netcode` and `com.twest.ages.move.netcode` (§14 decision 2). Ability prediction keys and move ticks stay separate: an ability that launches a character issues the move command on both peers at the same server tick.

---

## 10. Unity binding (`com.twest.ages.move`, namespace `Ages.Move`)

Depends on `com.twest.ages`, burst, collections, mathematics; Input System optional (`versionDefines`). Generated code in `Runtime/Generated/` (`AgesMove.g.cs`) and, because `ages_move_defs.h` is derived, `Runtime/EpicDerived/Generated/AgesMoveDefs.g.cs` (EULA-only folder). The generator needs that routing (§14 decision 1). The package loads an EULA-covered binary, so it carries the §1a notices and `LICENSE-UnrealEngine-EULA.md`. Menus under `Tools/AGES/Movement/…`.

### 10.1 Runtime components

- **`AgesMotionWorld`** (one per scene): world settings (tick rate = `Time.fixedDeltaTime`, history, rounds, speculation, character layer, query layer mask). A PlayerLoop system at the start of `FixedUpdate`, before the physics step:
  1. write dynamic body poses (`AgesMotionBody`), inputs and commands;
  2. `tick_begin`;
  3. per round: a Burst `IJobParallelFor` calls `step_range` through the `SharedStatic` table; a compaction job splits queries by kind into `CapsulecastCommand`, `BoxcastCommand`, `RaycastCommand` and `OverlapCapsuleCommand` arrays (layer mask from `channel`, `maxHits` 4); `ScheduleBatch`; a conversion job sorts hits by distance and fills `ages_move_query_result` (collider instance id → body id and surface flags through a `NativeHashMap`); hits at distance 0 are initial overlaps and get normal and depth from `Physics.ComputePenetration` on the main thread (rare); `NAV_PROJECT` uses `NavMesh.SamplePosition`; then `resolve_range`;
  4. `tick_end`; events to C# (`ModeChanged`, `Landed`, `Jumped`, `Impact`, `Corrected`); character transforms (kinematic `Rigidbody.MovePosition`/`MoveRotation` on the root) so other physics sees them.
  - In `PreLateUpdate`, `present_range` with `alpha = (Time.time − Time.fixedTime) / Time.fixedDeltaTime` writes each character's visual child.
- **`AgesCharacterMotor`**: needs a `CapsuleCollider` (radius, height/2) on the character layer; movement set asset; role; input from code (`Move(Vector3)`, `Look(Vector3)`, `Jump()`, `Crouch(bool)`) or Input System action references; root motion from an `Animator` (accumulates `deltaPosition/deltaRotation` per fixed tick into the input); C# API for moves and effects (`Launch`, `Dash`, `Teleport`, `QueueMove(AgesLayeredMoveAsset)`, `AddModifier`, `CancelTag`); readouts (`Mode`, `IsGrounded`, `Velocity`, `FloorNormal`).
- **`AgesMotionBody`**: marks a kinematic collider as a dynamic base; writes its pose every tick.
- **`AgesMotionSurface`**: per-collider overrides (walkable slope angle, refuse step-up).

### 10.2 Authoring assets (ScriptableObjects)

| Asset | Holds | Cooked by |
|---|---|---|
| `AgesMovementSet` | mode list (`[SerializeReference]` settings per kind, shown in metres and degrees), shared and stance settings, `AnimationCurve`s; cooked bytes | `set_cook` |
| `AgesLayeredMoveAsset` | one layered move preset (kind, params, curves) for code and the sample (dash, jump pad) | params struct at call time |

Cooking runs through the loaded library when the set is first registered (and again on *Reapply* after an edit); the bytes are cached in memory, not in the asset. Cooking on save/import, as first planned, is not built yet. A cook failure shows the logged reason. Defaults come from `settings_default`, so the inspector's "Reset" matches 5.9.

### 10.3 Editor tools

- Movement set inspector (UI Toolkit): per-mode foldouts, unit labels, "Reset to defaults", cook status.
- **Motion debugger** window (play mode): pick a character; mode, floor, velocity, active moves/modifiers/tags, last tick's queries drawn in the Scene view (green = answered, yellow = speculated and discarded), rounds and batches per tick (`world_stats`), history timeline with corrections (M3).
- Gizmos: capsule, floor normal, step height, perch radius.
- **Import: "Convert CharacterController"** (menu and context menu): adds `AgesCharacterMotor` + `CapsuleCollider` from the controller (radius, height, center), maps `stepOffset` → max step height and `slopeLimit` → `max_walk_slope_cos`, creates an `AgesMovementSet` if none is chosen, and disables the `CharacterController`.

### 10.4 Netcode (M3, `com.twest.ages.move.netcode`)

`AgesMotorNetwork : NetworkBehaviour`: roles from ownership; `NetworkConfig.TickRate` = world tick rate; the owning client sends `net_pack_inputs` each tick (unreliable); the server sends OWNER state to the owner and PROXY state to others (unreliable sequenced, batched per frame through `CustomMessagingManager`); `net_receive` + `resim_begin` + the re-simulation loop run at the start of the next fixed tick.

---

## 11. Unity test sample (`Packages/com.twest.ages.move/Samples~/MotionSample`, scene in `Assets/AgesSamples/Movement/`)

Our own content only. **Motion Playground** scene:
- flat ground; ramps at 30°, 44° and 50° (the 45° default limit refuses the last);
- stairs with 0.20, 0.35 and 0.45 m steps (0.40 m step height refuses the last);
- a ledge for perching, a wall corner (two-wall slide), a low tunnel (crouch, and stand-up blocked);
- moving platforms: an elevator, a shuttle and a rotating disc (`AgesMotionBody`);
- a jump pad (launch), a dash key (linear velocity move), a teleporter (instant effect), a double-jump character (multi-jump);
- HUD: mode, speed, rounds and host batches per tick, budget events.
- **Hot-swap mid-jump:** a button jumps, requests `HotSwap.Request("move")` at the apex, and compares the trajectory with a recorded ghost run without the swap (must match exactly).
- M3: **Net mode** with two clients over `LoopbackNet` (150 ms RTT, jitter, loss sliders, "force mispredict" which launches the server copy only), then over NGO with Unity Transport's network simulator.

Batch-mode validators (`<Unity> -batchmode -executeMethod Ages.Move.Tests.Validate…`) log `AGES-PASS`/`AGES-FAIL`: stairs climb, slope limit, platform ride (drift < 1 cm over 10 s), crouch tunnel, hot-swap mid-jump (bit-identical), rounds report (average and maximum batches per tick), and in M3 the two-client convergence check.

---

## 12. Tests (native)

- **A (core):** set cook/validate and blob fuzz (100k mutations, no crash, `AGES_ERR_CORRUPT_DATA`); handle staleness; journal behaviour (byte-equal match, slot overflow, budget); **round invariance** (both policies, provider, range splits 1/7/64 → identical blobs); character-vs-character sweeps; history ring wrap; state save/load byte round trip; `swaptest move` (5000 ticks, swap every 50, MATCH); `readelf -d` NEEDED libc/libm only.
- **B (sim):** walking accelerates to max speed with 5.9's friction maths; braking distance; step 0.35 m yes / 0.45 m no; slope cosine boundary; perch radius; two-wall slide in a corner; falling terminal speeds and air control; landing to walking with vertical cancel; jump apex `v²/2g` within 1%; jump-to lands at distance; launch forces mode; mixer priority and start-time ties; stance stand-up blocked by overlap; platform ride and leaving a moving base keeps its velocity; `sim_space_invariance`; `check_move_axes.sh`.
- **C (net):** remote-input fault rules against NP's (start fault, limit growth, overflow); reconcile selection (earliest tick wins, all characters roll back); re-simulation reproduces the server state bit for bit with the same answers; CLI loopback (`scenarios_move_net.c`): server + client worlds, 150 ms RTT, 5% loss: no correction without loss and no mispredict; one correction and convergence after a forced mispredict; packing round trip within quantization.

---

## 13. Licence, names and records

- Derived code only in `native/systems/move/epic/**` (incl. `epic/include`). Every derived file starts with the §1a header (5.9.0, tag and commit, original paths) above Epic's two notice lines, kept verbatim. No MIT/SPDX on derived files. `src/`, tests, the toy world, the CLI scenarios and all C# are ours.
- **Third party:** none (no `.tps` in Mover or NetworkPrediction). **MPL-2.0 does not arise:** neither module uses Eigen or fTetWild. If `phys` later brings Eigen in, it stays on `phys`'s side of the provider interface.
- **Off-limits code:** nothing on the SCOPE-ALL §2.3 list is in these modules.
- **Names:** no "Mover", "Chaos", "Unreal" or "Network Prediction" in type, package, namespace, asset or UI names. 5.9 tag names become `Move.*` tags. Docs may say "Mover-style".
- **SOURCES.md:** the first entry lists the files read for this design; each ported file is added.

---

## 14. Risks and decisions needed

**Risks**
1. **Query rounds (top risk).** Dependent sweeps make stairs and step-overs the worst case. Mitigations: speculation (`PREVIOUS_TICK`), the 16-round budget with a deterministic fallback, and the provider path through `phys`. The M1 spike measures batches per tick on the toy world (flat, slopes, stairs, ledge, platform) for both policies; if typical stairs need more than ~4 host batches, Unity's default moves to the `phys` provider. Measured ([spike1.md](spike1.md)): typical stairs need 1.3, so host rounds stay the default.
2. **Unity sweep semantics.** Unity sweeps don't report penetration depth for initial overlaps; the binding fills it with `Physics.ComputePenetration` on the main thread. Overlap-heavy scenes would make that costly; measure in the sample.
3. **Re-simulation cost in Unity.** A 150 ms correction at 60 Hz re-runs ~9 ticks, each with its query batches, in one frame. Fine for a few predicted characters; the debugger reports it.
4. **Determinism.** Same compiler family on both OSes, no fast-math; host query answers on client and server differ when their physics worlds differ (that is what reconcile is for).
5. **Port drift.** Mover is Experimental in 5.9 and changes every release; port pinned to the commit above.
6. **5.9 duplication.** Each layered move exists twice (legacy struct, instanced modifier logic). We port one path; tests pin behaviour to the legacy versions' maths.

**Decisions needed**
1. **Generator:** route `native/systems/*/epic/include` headers to `Packages/<pkg>/Runtime/EpicDerived/Generated/` (ability also needs the same). Until then `parse_move_headers.py` checks them.
2. **Shared netcode base** `com.twest.ages.netcode` (clock, `LoopbackNet`, batching) for both the ability and move adapters, owned by one of the two tracks.
3. **`phys` provider interface:** the `phys` side exposes a batch query entry compatible with `ages_move_query_fn` (or a thin adapter), callable from RANGE.
4. **Recorded deviations from 5.9** (to be confirmed): the blackboard rolls back fully; crouch intent is replicated input; root motion arrives as input; commands replace scheduled queues.
5. **No ABI change requested** (no `parallel_for` in the plugin context for this system).

---
