# Physics-driven animation: design (ages_physanim)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

AGES system **physanim**: ragdolls, active ragdolls that follow an animation, partial-body physics blends, hit reactions and get-up, and secondary motion simulated in the character's own space. Source: Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, cached in the local UE 5.9.0 source tree.

## 0. Decisions at a glance

1. **physanim is a controller, not a second solver.** All simulation runs in `ages_phys`. `ages_physanim` turns an animated pose into `phys` structs (body, shape and joint descriptors, kinematic targets, joint drive targets, forces) and turns body states back into a pose. It never calls or links `ages_phys`: it includes `ages/ages_phys.h` for the types, and the **host** passes the arrays across (ARCHITECTURE §1: the host connects systems). A host with another solver can translate the same structs.
2. **Two simulation modes per instance.** *World*: bodies live in a shared `phys` world with the level, in world space. *Local*: bodies live in a `phys` world of their own, in the character's component space (or a chosen bone's), and physanim adds the inertial forces of the moving frame. Local mode is what UE's rigid-body anim node does; it is stable at any character speed and costs no level collision.
3. **Controls are extra joints.** As in UE's PhysicsControl, the limit joints from the ragdoll asset stay as authored and each *control* is a separate all-free joint with drives (parent space), or a joint to the world (world space). Strength is a frequency in Hz with a damping ratio, converted to spring and damper in acceleration mode.
4. **Per-frame work is RANGE.** `pre_range` (pose in, commands out) and `post_range` (body states in, pose out) are Burst-schedulable over many characters. Applying the commands and stepping the world are the host's MAIN calls into `phys`.
5. **No ABI change in core, loader or `phys`.** `phys` API 1.0 already has everything needed: batched body commands, kinematic targets, batched joint targets, `joint_set`, `collision_ignore`.
6. **No third-party code.** The ported files use no Eigen or other libraries, and have no `.tps` files.

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Ragdoll asset (bodies, shapes, limit joints), cook, spawn into `phys`, pose write-back with per-bone blend weights, teleport and reset, blend in/out |
| M2 | Controls and body modifiers: parent-space and world-space controls, sets, multipliers, kinematic targets, profiles, skeletal-animation target velocities |
| M3 | Local simulation mode (inertial forces, clamps, external velocity and drag) |
| M4 | Hit reactions and get-up support; Unity editor tools (setup wizard, profile editor, debugger) |

### Left out, and why

| UE piece | Why not |
|---|---|
| `AnimPhysicsSolver*` and the AnimDynamics node | The solver reference has no licence (SCOPE-ALL §2.3). Never read, never ported. |
| `ImmediatePhysics`, Chaos solver, joint solver | `ages_phys` is already that solver. |
| `UPhysicsControlComponent` (4.2k lines), actors, Blueprint library, operator-based name generation | UObject and editor glue. The component drives arbitrary primitives; use `phys` joints directly for that. The ragdoll path is the `RigidBodyWithControl` node, which we port. |
| Rigid-body node world-object and cloth-collider collection | Needs scene queries from inside the anim graph. World mode covers level collision; a host may mirror colliders into a local world itself. |
| `PhysicsAssetUtils` (auto-generating bodies from the mesh) | Editor module. Our own setup wizard does it (§7). |
| Physics replication, networked ragdolls | a later `repl` system. |
| `SpringBone`, pose-driver and cloth nodes | Not physics-asset driven; springs are procedural nodes in `retarget`. |
| Simulation LOD, deferred simulation task | Scheduling is the host's. |
| Per-body CCD beyond `phys`, welding, non-uniform runtime scale | `phys` decides CCD; instance scale is uniform. |

## 2. Port map (UE 5.9 → AGES)

**PORT** = algorithm ported into `native/systems/physanim/epic/`; **ADAPT** = ported but restructured; **OWN** = our code. Paths relative to `Engine/`. `PC` = `Plugins/Animation/PhysicsControl/Source/PhysicsControl`, `AGR` = `Source/Runtime/AnimGraphRuntime`, `EPE` = `Source/Runtime/Engine/Private/PhysicsEngine`.

All the files named here are in the local UE 5.9.0 source tree (the whole 5.9.0 source). **How far each was read:** read in part: `PhysicsControlHelpers.h`, `RigidBodyWithControl.cpp` (drives, targets, modifiers, joint creation, kinematic targets), `PhysicsControlData.h` (data, multiplier and modifier defaults), `RigidBodyControlData.cpp`, `RigidBodyPoseData.cpp`, `RigidBodyNodeShared.cpp` (space motion), `AnimNode_RigidBody.cpp` (evaluation), the `PBDMinEvolution.cpp` block, `PhysAnim.cpp` (blend), `PhysicalAnimationComponent.cpp` (targets, motor strength), and the defaults in `ConstraintInstance.cpp`, `ConstraintTypes.cpp`, `ConstraintDrives.cpp`, `BodyInstance.cpp` and `ChaosConstraintSettings.cpp`. Rows marked *not ported* have no AGES code yet.

| UE source | Decision | What |
|---|---|---|
| `PC/Private/PhysicsControlHelpers.cpp`, `Public/PhysicsControlHelpers.h` | **PORT** | Strength ↔ spring/damper conversion (`k = (2πs)²`, `c = extra + 2·ratio·2πs`). *Not ported:* constraint-profile → control data |
| `PC/Private/RigidBodyWithControl.cpp` | **ADAPT** | `UpdateDriveSpringDamperSettings`, `CalculateTargetTM`, explicit targets as in `PhysicsControlComponentImpl.cpp` (control point only without animation, velocities in the animation target's frame), `ApplyControl` (targets and finite-difference target velocities, skipped after a missed frame), `UpdateBodyFromModifierData`, gravity multiplier as a force, `ApplyKinematicTargets` (all target spaces), control-joint creation settings |
| `PC/Public/PhysicsControlData.h`, `PhysicsControlData.cpp`, `RigidBodyControlData.cpp`, `RigidBodyPoseData.cpp`, `PhysicsControlRecord.cpp`, `PhysicsControlNameRecords.cpp` | **ADAPT** | Control data, multipliers, sparse updates, modifier data, defaults, named sets. `FName` → `ages_name_id`; maps → sorted arrays |
| `PC/Private/PhysicsControlAsset.cpp`, `AnimNode_RigidBodyWithControl.cpp` | **ADAPT** | Profile semantics (ordered sparse updates), reset on teleport or long gap, update order. Node and asset plumbing dropped |
| `AGR/Private/BoneControllers/RigidBodyNodeShared.cpp` | **PORT** | `CalculateSimulationSpaceMotion` (space velocity and acceleration, up-axis scale, clamps, world alpha), `FillBodyVelocityFromPose`. *Differs:* the velocity handed to a newly simulated body uses the sim-space angular velocity `phys` takes (UE forms it from `Next⁻¹ · Prev`). *Not ported:* external velocities in world space |
| `AGR/Private/BoneControllers/AnimNode_RigidBody.cpp` | **ADAPT** | Evaluation order, kinematic targets from the input pose, transfer of bone velocity when a body starts simulating. *Not ported:* the translation clamp to the reference length (off by default in UE) |
| `Source/Runtime/Experimental/Chaos/Private/Chaos/Evolution/PBDMinEvolution.cpp` (the `SimulationSpaceSettings` block), `Public/Chaos/Evolution/SimulationSpace.h` | **PORT** | Linear, Coriolis, centrifugal and Euler accelerations and drag of a moving frame, applied by us as acceleration commands |
| `EPE/PhysAnim.cpp` (`PerformBlendPhysicsBones`, `UpdateKinematicBonesToAnim`) | **ADAPT** | Pose blend: body world transform → relative to the parent's physics transform (`UpdateWorldBoneTM`) → lerp with the animation by blend weight, so a partial weight blends joint rotations |
| `EPE/PhysicalAnimationComponent.cpp` (`ComputeTargetTM`, `SetMotorStrength`) | *not ported* | Converting physical-animation settings to controls |
| `EPE/PhysicsAsset.cpp`, `PhysicsConstraintTemplate.cpp`, `ConstraintInstance.cpp`, `ConstraintDrives.cpp`, `SkeletalBodySetup.cpp` | **OWN** (defaults only) | The asset follows their defaults (soft angular limits 50 × 100000 and 5 × 1000 in acceleration mode, linear projection 1, body linear damping 0.01, angular 0) and the twist X / swing frame convention; disabled pairs stand in for the collision-disable table. No code ported |

Own code (MIT): ABI, asset blob and cooker, instance bookkeeping, state save, blend ramps, hit reactions, get-up query, debug read-back.

## 3. Data model

**Ragdoll asset** (`AGES_PHYSANIM_ASSET_RAGDOLL`, `'ARAG'`): immutable blob cooked from `ages_physanim_ragdoll_desc`.
- *Bodies*: one per physical bone, with primitive or `phys` geometry shapes in bone space, mass, damping, default movement type, blend weight, gravity multiplier, set bits.
- *Limit joints*: child body, parent body, two joint frames, motion types, limits, soft-limit settings.
- *Controls*: name, parent body (or world), child body, set bits, control data.
- *Profiles*: named lists of sparse control and modifier updates.
- *Disabled pairs*, the collision filter, bone parents and the reference pose.

The skeleton is named by content hash (`ages_anim_types.h`), so the same skeleton blob serves `anim`, `retarget`, `motion` and physanim. physanim does not need `anim` loaded.

**Instance** (`ages_physanim_instance`): asset id, simulation mode, uniform scale, the `phys` body and joint handles the host bound, effective control and modifier data, targets, ramps and reaction timers, previous target and frame transforms.

**Body transform = bone transform.** A body's origin is its bone's origin; shape offsets carry the rest. No extra bone-to-body table is needed.

## 4. C ABI

`native/systems/physanim/include/ages/ages_physanim.h` (system `physanim`, API 1.0). Internal declarations of the ported maths: `native/systems/physanim/epic/internal/ages/epic/ages_physanim_epic.h`.

| Group | Functions | Thread |
|---|---|---|
| Assets | `ragdoll_cook` | ANY |
| | `asset_register`, `asset_unregister` / `ragdoll_info` | MAIN / READ |
| Instances | `instance_create`, `instance_destroy` / `instance_layout` | MAIN / READ |
| Spawn | `instance_build_bodies`, `instance_bind_bodies`, `instance_build_joints`, `instance_bind_joints`, `instance_disabled_pairs`, `instance_unbind` | MAIN |
| Control | `space_settings_set`, `controls_set`, `multipliers_set`, `modifiers_set`, `control_targets_set`, `kinematic_targets_set`, `profile_apply`, `blend`, `react` | MAIN |
| Frame | `pre_range`, `post_range` | RANGE |
| Read-back | `instance_recovery`, `instance_controls` | READ |

**Spawn protocol** (once per ragdoll):
1. `instance_create`, `instance_layout` → array sizes.
2. `instance_build_bodies(pose)` → `ages_phys_body_desc[]` + `ages_phys_shape_desc[]`; host calls `phys.bodies_create`; `instance_bind_bodies`.
3. `instance_build_joints` → `ages_phys_joint_desc[]` (limit joints first, then control joints, which start disabled); host calls `phys.joint_create` for each; `instance_bind_joints`.
4. `instance_disabled_pairs` → host calls `phys.collision_ignore`.

**Frame protocol** (many instances at once):
1. Host evaluates animation; fills one `ages_physanim_pre_item` per instance (pose, component transform, last body states).
2. `pre_range` (jobs) → body commands, joint targets, joint desc updates.
3. Host: `phys.bodies_apply`, `phys.joint_set`, `phys.joints_set_targets`, `phys.world_step`, `phys.bodies_get_state`.
4. `post_range` (jobs) → blended model-space pose.

Rules: an instance appears at most once per batch; a RANGE call writes only its own items and that instance's temporal state; no allocation in RANGE.

**State and hot-swap.** One REQUIRED chunk `'PAIN'` holds every instance, including bound `phys` handles (which also survive a `phys` swap). Ragdoll assets are re-registered by the host with the same ids before `state_load`. Capabilities: `STATE_SAVE | BATCH_JOBS | DETERMINISTIC` (debug read-back is `instance_controls`).

## 5. Dependencies

| On | How | State on main |
|---|---|---|
| `ages_core`, ABI, loader | static / contract | built |
| `phys` | header types only (`ages_phys.h`); the host calls it | built |
| animation core | `ages_anim_types.h` (skeleton, transforms, ease curves) | built |
| `retarget`, `motion` | optional, through the pose array: retarget or motion-match first, then physanim | built |
| `com.twest.ages.physics`, `.anim`, `.editor` | Unity packages | built |

No new third-party libraries, so nothing is added to `native/third_party/`.

## 6. Unity binding (`com.twest.ages.physanim`)

Engine side only; no maths that must match the library is repeated in C#.

| Type | Role |
|---|---|
| `AgesRagdollAsset` (ScriptableObject) | Authoring data; cooks to the blob on save and import (`CookStatusView`) |
| `AgesRagdoll` (component) | One character: asset, mode, world reference, blend, API for `Activate`, `Deactivate`, `Hit`, `GetUp`, `ApplyProfile` |
| `AgesPhysAnimSystem` | `SystemHandle<AgesPhysAnimApi>`, asset registration, re-registration after swaps |
| `PhysAnimLoop` | PlayerLoop systems and Burst jobs |

**Animator timing** (the top risk for this row). The Animator writes bones after `Update`; `phys` steps in `FixedUpdate`.
1. After `LateUpdate` scripts: capture the animated local pose with `TransformAccessArray` jobs into model space. Keep a copy.
2. Schedule `pre_range`; apply the commands to the `phys` world.
   - *World mode*: the shared world steps on its own in the next `FixedUpdate`, so targets act one frame late. Documented; local mode has no such delay.
   - *Local mode*: physanim owns the world (`autoSimulate` off) and steps it here with a fixed-step accumulator.
3. `post_range` from the newest body states (interpolated between the last two for world mode); write bones in model-to-local jobs.
4. At the start of the next frame, **restore the captured animated pose** before the Animator evaluates, so bones the Animator does not write never feed physics output back into the targets.

Characters without an Animator use the same path; the captured pose is whatever scripts left in the transforms. `Animator.updateMode = Fixed` is supported by capturing after the fixed animation step.

## 7. Editor (`docs/EDITOR-UX.md`)

All UI Toolkit, on `Ages.EditorKit`; no modal dialogs; undo and multi-edit everywhere.

| Tool | What |
|---|---|
| `Window/AGES/Physics Animation/Ragdoll Editor` (`AgesWindow`) | Bone tree + 3D preview; add, mirror and delete bodies, shapes and joints; limit handles in the preview and the Scene view; sets; disabled-pair matrix |
| Setup wizard (inside the editor window) | From a `SkinnedMeshRenderer`: capsules/boxes fitted to skin weights, joint frames from bone directions, humanoid limit presets, parent-space controls per joint. Our own code |
| Profile tab | Named control profiles as a table (rows = controls or sets, columns = strength, damping, max force), live-editable in Play mode |
| `AgesRagdoll` inspector | Mode, blend slider, test buttons (Hit, Drop, Get up), cook status, issues with fixes |
| `Window/AGES/Physics Animation/Debugger` | Live instances, per-control strength and error (`PlotView`), body states, library status chip |
| Scene overlay | Toggle shapes, joint limits, control targets |
| Create menu / icons | `Assets/Create/AGES/Physics Animation/Ragdoll`, `GameObject/AGES/…`; `[Icon]` on both types |

Validation: bone missing from the skeleton, body without shapes, joint whose bodies are not an ancestor pair, mass ratios above 20:1 across a joint, overlapping adjacent shapes without a disabled pair. Each with a fix button.

## 8. Tests and validator

Native (`native/systems/physanim/tests/`, run with `scripts/test_native.sh`):
- **cook**: round trip, content hash, rejection of bad indices, cycles and truncated or bit-flipped blobs (fuzz smoke).
- **math**: strength/spring conversion, target and target-velocity cases, space motion for pure translation and pure rotation, inertial accelerations against closed forms, pose blend at weights 0 and 1.
- **integration**: link `phys` objects into the test; a 3-body chain follows a kinematic root within a bound; a world-space control holds a body against gravity; blend-out returns the animation pose exactly.
- **state**: save, load into a fresh context, identical outputs; refused on a corrupt chunk.
- **determinism**: same inputs twice and split ranges (1 vs many) give identical bytes.
- **axes**: the integration scenario under a right-handed Z-up `ages_space` and under left-handed Y-up (`scripts/check_physanim_axes.sh`).
- `native/tests/headers/check_physanim_headers.sh`: gcc, clang, MinGW; C11 and C++17.
- `ages_host_cli` scenario with hot-swap every N frames, compared with an uninterrupted run.

**Validator** (Unity, `com.twest.ages.physanim/Editor/PhysAnimValidator.cs`, batch-mode entry `Ages.PhysAnim.Editor.PhysAnimValidator.Run`): layout dump against `UnsafeUtility.SizeOf`; cook a generated humanoid; spawn 1 and 32 ragdolls in a temporary scene; check no NaN, drop-and-settle, active-ragdoll tracking error, get-up facing, hot-swap mid-simulation; write a report and exit non-zero on failure.

**Budget to measure, not yet measured:** `pre_range` + `post_range` for 100 characters of 20 bodies under 0.5 ms on the dev machine's job threads, excluding `phys`.

## 9. Licences

- `epic/` (native) holds all derived code, each file with the §1a header and Epic's copyright line. The public header, the cooker, plugin glue and C# are our own (MIT).
- The package carries `LICENSE-UnrealEngine-EULA.md`, the fork notice in `package.json`, and README royalty and credit notes (§1a).
- The C# binding is published as source (EULA §4, ARCHITECTURE §1a rule 6). No C# is ported.
- Names: library `physanim`, display name "Physics Animation". No Unreal product names in identifiers or UI.
- Patents: rigid-body ragdoll control is outside the techniques SCOPE-ALL §2.1 flags beyond the solver itself (covered with `phys`).
