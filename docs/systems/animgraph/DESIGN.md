# Animation graph: design (ages_animgraph)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES): the animation graph runtime. Blend spaces, aim offsets, per-bone layered blending, state machines, montages and sync groups, evaluated for many characters at once in a native library, with a Unity graph editor.

| Contract | Who | What it is |
|---|---|---|
| `native/systems/animgraph/include/ages/ages_animgraph.h` | public ABI (our code, MIT) | Function table, asset cook inputs, instances, commands, the per-frame batch |
| `native/systems/animgraph/include/ages/animgraph/modules.hpp` | internal C++ (our code, MIT) | The line between track A (graph core) and track B (blend profiles, blend spaces, montages, sync) |
| `native/systems/animgraph/include/ages/animgraph/core.hpp` | internal C++ (our code, MIT) | The line between track A and track C (plugin glue, tests) |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, read from local copies.

**Source availability.** The first pass was written before most of these files had been read. §2.2 says what was then ported and what was not.

---

## 0. Decisions at a glance

1. **A fourth animation library, `ages_animgraph` (system `animgraph`).** It links `ages_animcore` (static: skeleton, clip and mask blobs, ACL decode, pose maths, asset registry) like `retarget` and `motion`. `ages_anim` stays small and free of derived code; `animgraph` links `epic/`, so its binary is under the EULA (ARCHITECTURE §1a).
2. **A flat, cooked graph.** UE's anim blueprint compiles to a tree of `FAnimNode_*` structs plus script bytecode for rules. We cook a pointer-free blob: nodes in dependency order, state machines, transitions, condition lists, a parameter table. There is no script: rules are condition lists over parameters, time and node state, and anything else is game code writing a parameter.
3. **One RANGE entry per frame.** `evaluate_range` does, per instance: apply parameters and montage commands → update weights top-down (state machines, blends) → collect and tick sync groups → sample and blend bottom-up → montage slots → events, curves, root motion. Instances don't touch each other.
4. **Systems never link each other** (ARCHITECTURE §1). Inertialization stays in `ages_motion`: a transition marked `INERTIALIZE` switches instantly and reports a request, which the host passes to `motion.inertialize_request`, then runs `motion.inertialize_range` on the output. Motion matching, Mecanim output or a retargeter plug in through an **external pose** node. State machines are our own here, not `ages_hsm`: UE's animation state machine blends poses during transitions, which `hsm` doesn't model.
5. **Not UAF.** `Engine/Plugins/Experimental/UAF` is experimental in 5.9 and is a new, differently shaped framework. Nothing from it is ported. Revisit when Epic ships it as production code.
6. **Axis- and unit-neutral**, with the animation system's rules (`docs/systems/animation/DESIGN.md` §8): axes from `ages_space`, centimetre literals scaled, `// AGES-AXIS-OK:` on any world-component read in derived code.
7. **Unity runs two ways**, as the other animation packages do: drive transforms from a native batch (many characters), or feed an `Animator` through an animation job (one hero character that keeps Mecanim features).

---

## 1. Scope and milestones

| M | Content | Track |
|---|---|---|
| M1 | Graph cook and validate, instances, parameters; nodes: clip, reference pose, external pose, blend by weight, blend list by index/bool, additive, cached pose, output; root motion, curves, events; state save | A |
| M2 | State machines: transitions, conditions, priorities, conduits, interrupts, blend curves and blend profiles; per-bone layered blend with branch filters | A |
| M3 | Blend spaces 1D and 2D (triangulation and grid), smoothing, aim offsets (mesh-space rotation additive) | B |
| M4 | Montages: sections, section links, blend in/out, slots and slot groups, play/stop/jump commands, montage events; sync groups across the graph (leader/follower, markers) | B |
| M5 | Skeletal control nodes: bone modify, two-bone IK, look-at (using `native/epic/anim`) | A |
| M6 | Unity package: assets, graph editor, blend space and montage editors, debugger, component | D |

**Left out, and why**

| Left out | Why |
|---|---|
| Anim blueprints, the script VM, property access | Replaced by parameters and condition lists (§0.2). UE's compiler is developer code bound to UObject |
| UAF (`Experimental/UAF/*`) | Experimental (§0.5) |
| Linked anim graphs and anim layer interfaces | Later: a graph-in-graph node once the base graph is stable |
| AnimDynamics (`AnimNode_AnimDynamics`, `AnimPhysicsSolver*`) | The solver references paper code with no licence (SCOPE-ALL §2.3). **Never port** |
| Rigid-body node, physics asset, ragdoll | Row 17 `physanim` |
| Pose assets, pose drivers (RBF), morph targets | Needs a pose-asset cook; later. Curves are output, so hosts drive blend shapes |
| Notify state classes, Blueprint notifies | Events out; the host runs the code |
| Replication of montages | The host replicates its commands; the library is deterministic given the same commands and `dt` |
| Mirroring (`MirrorDataTable.cpp`) | `ages_motion` already has a mirror table; a mirror node is later |
| Control Rig nodes | Row 32 `rigvm` |
| Eigen | UE's AnimGraphRuntime module depends on it for nodes we don't port. This library links none (confirm when files are fetched) |

---

## 2. Port map

Legend as in the animation design: **PORT** algorithm into `epic/`, UObject and containers removed. **ADAPT** ported but restructured. **OWN** our code. **ENGINE** Unity binding. **SKIP** not used. Paths relative to `Engine/Source/Runtime/`.

### 2.1 Cached (in a local checkout today)

| UE 5.9 file | Lines | Decision | Track | Notes |
|---|---|---|---|---|
| `Engine/Private/Animation/AnimationRuntime.cpp` | 3172 | **ADAPT** | A | `BlendPosesTogether` (weighted n-way blend with quaternion hemisphere alignment), `BlendPosesTogetherPerBone`, `BlendPosesPerBoneFilter` + `CreateMaskWeights` (layered blend, branch filters, mesh-space rotation), `ConvertPoseToMeshRotation`, the `Accumulate*Additive*` family, `AdvanceTime` |
| `Engine/Public/AnimationRuntime.h` (in `ue59-animation`) | 823 | **ADAPT** | A | Types for the above |
| `Engine/Private/Animation/AnimInstance.cpp` | 5287 | **ADAPT** (montage control only) | B | `Montage_Play/Stop/Pause/JumpToSection/SetNextSection`, `Montage_Advance`, `UpdateMontageSyncGroup`, slot animation helpers. The rest is UObject lifecycle: SKIP |
| `Engine/Private/Animation/AnimNode_Inertialization.cpp`, `AnimNode_DeadBlending.cpp` | 2663 | **SKIP** | — | Already ported into `ages_motion` |
| `Engine/Private/Animation/MirrorDataTable.cpp` | 878 | **SKIP** (later) | — | |

### 2.2 Read in the second pass (full source, commit 3eff677)

Paths are under `Engine/Source/Runtime/`. "Done" means written, **not compiled or tested**.

| UE 5.9 files | State | What was taken, and what was not |
|---|---|---|
| `Engine/Private/Animation/BlendSpace.cpp` | Done, `epic/blend_space.cpp` | Sample lookup (segments, triangles), sample list clean-up, constant-speed weight smoothing, weighted length. Not: per-bone sample smoothing, marker sync inside a blend space, the grid, `FBlendFilter`'s other kinds. The triangulation is our own (`src/cook_media.cpp`), not UE's generator |
| `Engine/Private/Animation/AnimMontage.cpp` | Done, `epic/montage.cpp` | Play, stop, weight update, advance, sections, auto blend-out, groups. Not: branching points, marker sync, time stretch curves, per-montage inertialization |
| `Engine/Private/Animation/AnimSync.cpp`, `AnimSequence.cpp` (marker phase) | Done, `epic/sync.cpp` | Leader election, marker position matching, normalized-time fallback. Not: stepping followers through passed markers, mirroring, exclusive leaders, transition roles |
| `Engine/Private/Animation/BlendProfile.cpp` | Done, `epic/blend_profile.cpp` | Per-bone time and weight factors. The caller passes an already eased alpha, which differs from UE's order |
| `AnimationCore/Private/TwoBoneIK.cpp` | Done, `epic/skeletal_control.cpp` | Joint placement without stretching |
| `AnimGraphRuntime/Private/BoneControllers/AnimNode_{ModifyBone,LookAt}.cpp` | Own code | Translation offset only; plain aim with an angle limit. Control spaces and the other options are not ported |
| `Engine/Private/Animation/AnimNode_StateMachine.cpp`, `AnimStateMachineTypes.cpp` | **Not ported** | `src/state_machine.cpp` is our own implementation of the contract's semantics, written before the file was available. Compare against UE before calling it equivalent |
| `Engine/Private/AlphaBlend.cpp` | Not used | Easing is `AGES_EASE_*` from animcore |
| `AnimGraphRuntime/Private/AnimNodes/*` (blend lists, layered blend, additive, players, slot) | Own code | Node semantics follow the contract in `ages_animgraph.h`; not compared file by file |


## 3. Data model

| Asset (fourcc) | Cook entry | References | Content |
|---|---|---|---|
| Skeleton `ASKL`, clip `ACLP`, mask `AMSK` | cooked by `ages_anim`, registered here too | | Shared blobs (`ages_anim_types.h`) |
| Blend profile `ABPF` | `blend_profile_cook` | skeleton | Per-bone factor, mode time or weight |
| Blend space `ABSP` | `blend_space_cook` | skeleton, clips | 1 or 2 axes, samples, cooked triangulation or 1D segments, smoothing, aim-offset flag |
| Montage `AMNT` | `montage_cook` | skeleton, clips | Segments, sections, links, slot name, blend in/out, events, sync group |
| Graph `AGRF` | `graph_cook` | all of the above, graphs of none | Parameters, nodes, state machines, states, transitions, conditions |

- Blobs follow `ages_asset_header` and the animation rules: pointer-free, references by content hash, validated in full on register, ids chosen by the host. Register order: skeleton → clips, masks, blend profiles → blend spaces, montages → graphs.
- **Graph shape.** Node `i` may only take inputs `< i`, so one forward pass evaluates and one backward pass spreads weights. A state names its output node, and a node feeding several parents is the cached pose. The last node is the graph output.
- **Parameters** are float, int, bool or trigger, addressed by `ages_name_id`. All values cross the ABI as float (int and bool exact below 2^24). A trigger clears when a transition consumes it.
- **Instance state**: parameter values, per node (time, smoothed blend values, blend-list weights, cached-pose flags), per state machine (active state, transition stack), montage instances, sync group positions.
- **Poses** are `ages_transform[]` in skeleton order, LOCAL by default. **Curves** use a layout fixed at instance create. **Root motion** is the per-frame delta in the root's space, as `ages_anim` reports it.

---

## 4. The C ABI

ARCHITECTURE §2–§4 and the `ages_anim` conventions. System name `animgraph`, API 1.0, state schema 1. The header is the reference; the table is:

| Group | Entries | Marking |
|---|---|---|
| Assets | `asset_register`, `asset_unregister`, `asset_info` | MAIN, MAIN, READ |
| Cook | `blend_profile_cook`, `blend_space_cook`, `montage_cook`, `graph_cook` | ANY |
| Queries | `graph_info`, `graph_param`, `blend_space_weights`, `montage_info` | READ |
| Instances | `instance_create`, `instance_destroy`, `instance_reset` | MAIN |
| Input | `set_params`, `montage_commands` | MAIN |
| Frame | `evaluate_range` | RANGE |
| Readback | `instance_nodes`, `instance_machines`, `instance_montages` | READ |

Cook diagnostics (which node, which transition, why) come back in a caller-provided array, so the editor can mark graph nodes.

**Frame pattern**: MAIN `set_params` + `montage_commands` → N × RANGE `evaluate_range` → host reads poses, root motion, curves, events and inertialization requests.

**Capabilities**: `STATE_SAVE`, `BATCH_JOBS`, `DEBUG_SNAPSHOT`. `DETERMINISTIC` only after the Linux/Windows state comparison passes.

**Hot-swap**: state chunk `AGIN` (required) holds each instance: handle id, desc copy, parameters, node state, machine stacks, montage instances, sync positions. Caches (resolved indices, scratch) are rebuilt from the re-registered assets. Round-trip must be byte-identical, and the next frame must equal an unswapped run.

---

## 5. Unity binding and editor

Package `com.twest.ages.animgraph`, namespace `Ages.AnimGraph`. Depends on `com.twest.ages`, `com.twest.ages.anim` (skeleton, clip, mask assets, importer) and `com.twest.ages.editor`. Graph and montage windows follow `docs/EDITOR-UX.md`. It carries the EULA notices of ARCHITECTURE §1a.

| Piece | What |
|---|---|
| Assets | `AgesBlendSpace`, `AgesBlendProfile`, `AgesMontage`, `AgesAnimGraph` (the importer's main object of a `.agesanimgraph`). Cooked bytes stored in the asset; Create menu `Assets/Create/AGES/Animation Graph/…` |
| Component | `AgesGraphAnimator` (`Component/AGES/Animation Graph/Graph Animator`): graph, curve layout, `SetFloat/SetBool/SetTrigger`, `PlayMontage/StopMontage/JumpToSection`, root-motion mode, C# events. One world object batches all of them |
| Graph editor | Graph Toolkit graph and state machine views; nodes with typed pose and value ports; cook diagnostics mapped to nodes; live weights and active states for the selected character |
| Blend space editor | `Window/AGES/Animation Graph/Blend Space`: a 1D strip or 2D canvas, drag clips onto it, drag samples, triangle overlay, a preview cursor with the resulting weights and a 3D preview |
| Montage editor | `Window/AGES/Animation Graph/Montage`: `TimelineStrip` with segments, section pins, links, blend handles, events; scrub preview |
| Debugger | `Window/AGES/Animation Graph/Debugger`: node weights, machine state and transition history, montages, sync groups, parameters (editable in Play mode), `NativeLibraryStatus`, log |
| Menus and checks | `Tools/AGES/Animation Graph/Validate All`; icons; docs links; no modal dialogs; `editor.audit`, `editor.windows`, `editor.undo` |

---

## 6. Dependencies on systems already on main

| Needs | What it uses |
|---|---|
| Native core, loader, `ages_core` | Containers, blobs, dmath, plugin glue |
| `ages_animcore` (`native/systems/anim/animcore`) | Skeleton/clip/mask blob views, ACL decode, `local_to_model`, blend and additive kernels, `Registry`, `Scratch`, `Space` |
| `ages_anim_types.h` | Assets, clip events and sync markers, easing, `ages_anim_event` |
| `native/epic/anim` | Two-bone IK, CCD, FABRIK (M5) |
| `ages_anim` library | Only to cook skeletons, clips and masks (editor) |
| `ages_motion` | Optional, host-side: inertialization, motion matching as an external pose |
| `com.twest.ages`, `.anim`, `.editor` | Loader binding, authoring assets, editor kit |

No change to any core ABI header is needed. Event kinds from 100 up are ours (`ages_anim_event.kind`), and new asset fourccs are declared in `ages_animgraph.h`.

---

## 7. Tests and validator

**Native (ctest, `native/systems/animgraph/tests/`)**
- Blend math: n-way, per-bone, additive and mesh-space cases against hand-computed values.
- State machine scripts: priorities, interrupts, conduits, automatic transitions, trigger consumption.
- Blend spaces: weights sum to 1, exact at samples, continuous across triangle edges, clamped outside.
- Montages: section order and loops, blend weights over time, events exactly once at any `dt`, slot group interruption.
- Sync groups: followers stay in marker phase with the leader over 10k frames.
- State round-trip and swap under load; `fuzz_blobs` for every blob kind; `space_invariance` in three host spaces; derived-code axis grep (add `native/systems/animgraph/epic` to `scripts/check_anim_axes.sh`).
- `ages_host_cli` scenario `animgraph`; header check `native/tests/headers/check_animgraph_headers.sh`; `check_unloadable.sh`.

**Unity validator** `Ages.AnimGraph.Editor.Validation.Run`, one `AGES-PASS`/`AGES-FAIL` line each: `abi.layout`, `lib.load`, `cook.assets`, `play.pose` (sample scene against a golden pose), `play.statemachine`, `play.montage`, `play.rootmotion`, `swap.midblend`, `editor.audit`, `editor.windows`, `editor.undo`, `player.build`.

**Sample** `Assets/AgesSamples/AnimGraph`: a locomotion state machine over a 2D blend space, an upper-body montage slot with a layered blend, an aim offset, 100 characters.

---

## 8. Licence and names

- Derived C/C++ only in `native/systems/animgraph/epic/`, with the ARCHITECTURE §1a header and Epic's notices kept. Everything else is MIT. No C# is ported.
- Names: `animgraph`, "blend space", "montage", "sync group", "slot" are ordinary words. No Unreal product names ("Anim Blueprint", "UAF", "Persona") in identifiers or UI.
- No third-party code is added. If a fetched module has a `.tps` file under a ported folder, list it here and in `SOURCES.md` before porting.

---

## 9. Risks

| Risk | Handling |
|---|---|
| The state machine and graph nodes are not checked against UE | Compare `src/state_machine.cpp` and `src/evaluate.cpp` with the files in §2.2 |
| Overlap with Mecanim | The value is batch evaluation, per-bone layering, montages with sections, marker sync, hot-swap; say so in the manual and don't chase Mecanim features |
| Authoring is half the work | M1 can be driven by a code builder (`AgesAnimGraphBuilder`) before the graph editor exists |
| Size (SCOPE-ALL: XL) | Milestones are shippable in order; M1+M2 is already a usable graph runtime |
| Patents | The EULA grants no third-party patent licence (SCOPE-ALL §2.1). No specific filing is known for this area; include it in a freedom-to-operate review |
