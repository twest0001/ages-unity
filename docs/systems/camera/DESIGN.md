# Camera: design (ages_camera)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **camera**: gameplay cameras. Camera rigs made of small nodes, a blend stack with authored transitions, a director that picks the rig, framing, collision push, dampers and camera shakes, in the style of UE 5.9's Gameplay Cameras.

Contract: `native/systems/camera/include/ages/ages_camera.h` (public, MIT) and `native/systems/camera/epic/internal/ages/epic/ages_camera_epic.h` (derived, internal).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (section 11).

---

## 0. Decisions at a glance

1. **One native library, `ages_camera`.** Everything that decides where the camera is runs in it. The engine supplies targets, input and ray/sphere casts, and applies the resulting pose to its own camera.
2. **Cooked "camera sets", not object graphs.** UE evaluates a tree of UObject nodes. AGES cooks one blob per camera set: rigs (flat node lists), transitions, shakes and director rules. The library both cooks and validates it, so there is one format owner.
3. **The pose is a plain struct** with a vertical field of view in radians, whatever axis the asset was authored with.
4. **No host callbacks for collision.** The library emits query requests; the host answers them. Rigs in the main layer use the previous frame's answer (UE's async mode). Collision nodes in the global layer may ask for a same-frame answer between `evaluate_range` and `resolve_range` (section 5.1).
5. **RANGE over views.** Each view owns all its state, so views evaluate in parallel jobs. Split screen needs a few views; AI and security cameras may need dozens.
6. **Rig selection is data or host code.** A priority rule list covers the common cases. UE's StateTree and Blueprint directors become `view_activate_rig`, which a host script or an `hsm` machine calls. `ages_camera` links no other system.
7. **Deterministic and hot-swappable.** All state is POD in the state blob; blends and shakes continue across a swap.
8. **Cinemachine stays the alternative.** The value here is the rig/transition/layer model, engine neutrality, determinism and hot-swap, not a feature race. The two must not drive the same Unity `Camera` (the validator reports it).

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Cooked sets; views and contexts; core nodes (attach, offset, set location/rotation, boom arm, input and control rotation, dampen, lens); main-layer blend stack with transitions and orientation initialisation; director rules and explicit activation; state and hot-swap; Unity brain, target and authoring |
| M2 | Collision push (previous-frame and same-frame queries); framing (dolly, panning); shakes (wave, Perlin, envelope, play spaces) and world shake sources; base/global/visual layers |
| M3 | Auto rotate, auto focus, spline offset/orbit/FOV, orbit and location/rotation blends, rig merging, debugger polish, samples |

### Left out, and why

| UE 5.9 | Why |
|---|---|
| `Engine/Private/Camera`: `PlayerCameraManager`, `CameraModifier*`, `CameraComponent`, `CameraActor`, `CameraStackTypes`, `CameraModularFeature` | The older camera path, tied to `AActor`/`APlayerController`. Gameplay Cameras replaces it, and Unity's `Camera` is the host object. Only the shake base class is ported (section 2.2). |
| `CameraPhotography.cpp` | A front end for NVIDIA Ansel (third-party SDK). Never ported. |
| `CameraLensEffectInterface`, `CameraAnimationHelper`'s sequence player, `EngineCameras/Animations`, `Legacy/*` (Matinee shake) | Particle lens effects, Sequencer camera animations (the `cine` system), deprecated code |
| Blueprint node, evaluator and director; StateTree director and schema | Scripting-VM bound. Replaced by `view_activate_rig` and director rules |
| `Core/CameraObjectRtti`, `ObjectTreeGraph*`, `Build/*`, variable and parameter *assets*, `Helpers/*`, `Compat/*`, live edit | UObject reflection and editor build. Our cooker and Unity inspectors replace them |
| IK aim, view-rotation preview (stateless evaluation) | Needs animation integration. Later, if asked |
| `OcclusionMaterialCameraNode` | Changes materials on actors: engine work. M3 may add a "view occluded by" query event |
| `PostProcessSettingsCollection` | URP post-processing is Volume based. The binding maps a rig's name id to a `Volume` weight (our code) |
| Gameplay Cameras debug blocks and renderer | Our own debugger and gizmos |
| `MovieScene/*` | Cinematics (`cine`) |
| Tests under `Private/Tests` | Read for behaviour; we write our own |

---

## 2. Port map (UE 5.9 to AGES)

**PORT** algorithm ported into `native/systems/camera/epic/`, renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code. Paths are under `Engine/Plugins/Cameras/GameplayCameras/Source/GameplayCameras/` unless they start with `Engine/` or `EngineCameras/`.

### 2.1 Gameplay Cameras

| UE 5.9 source (`Private/` + matching `Public/`) | Decision | AGES file | Notes |
|---|---|---|---|
| `Core/CameraPose`, `CameraRigJoints`, `Math/CameraPoseMath`, `Math/CameraNodeSpaceMath` | ADAPT | `epic/cam_pose.cpp` | Pose fields, per-field lerp, focal length vs FOV blending, offset spaces. Rotator to quat plus yaw/pitch/roll about `ages_space` axes |
| `Math/CriticalDamper`, `ValueInterpolators/*` | PORT | `epic/cam_interp.cpp` | Critical damper (driven form), IIR, double IIR, acceleration/deceleration |
| `Core/BlendCameraNode`, `Nodes/Blends/{Pop,Linear,Smooth,Easing,Simple,Reverse,Interrupted,LocationRotation,Orbit}BlendCameraNode` | ADAPT | `epic/cam_blend.cpp` | Blend factor and result blending. Easing curves are the standard formulas, written by us |
| `Core/TransientBlendStackCameraNode`, `BlendStackCameraNode`, `PersistentBlendStackCameraNode`, `DefaultRootCameraNode`, `BlendStackRootCameraNode` | ADAPT | `epic/cam_stack.cpp` | Push, merge eligibility, freeze, pop-below-when-full; layers Base, Main, Global, Visual |
| `Core/CameraRigTransition`, `Transitions/*`, `Helpers/CameraRigTransitionFinder` | ADAPT | `epic/cam_transition.cpp` | Old rig's exit transitions, its set's shared ones, new rig's enter transitions, its set's shared ones, as UE. Tags are name ids |
| `Core/CameraEvaluationContextStack`, `Directors/{PriorityQueue,Single}CameraDirector`, `CameraSystemEvaluator` | ADAPT | `epic/cam_system.cpp` | Highest priority context wins, latest on a tie; orientation initialisation (`ECameraRigInitialOrientation`); update order |
| `Nodes/Common/{BoomArm,Offset,SetLocation,SetRotation,FieldOfView,DampenPosition,DampenRotation,LensParameters,Filmback,ClippingPlanes,Orthographic,BodyParameters}`, `Nodes/Attach/AttachToPlayerPawn` | ADAPT | `epic/cam_nodes.cpp` | Node run functions. Boom arm "pull" interpolation kept exactly |
| `Nodes/Input/{Input1D,Input2D,InputAccumulator2D,DrivenControlRotation}`, `Services/{PlayerControlRotation,OrientationInitialization}Service` | ADAPT | `epic/cam_input.cpp` | Input is read from host variables, not UE input actions |
| `Nodes/Collision/CollisionPushCameraNode` | PORT | `epic/cam_collision.cpp` | Safe position, push factor, separate push and pull interpolators |
| `Nodes/Framing/*`, `Math/CameraFramingZoneMath`, `CameraAimingMath` | PORT | `epic/cam_framing.cpp` | Dead and soft zones, reframe damping, re-engage and disengage times, dolly and panning |
| `Nodes/Input/AutoRotateInput2D`, `Nodes/Common/{AutoFocus,Spline*}` | ADAPT | `epic/cam_nodes.cpp` | |
| `Services/CameraShakeService`, `Core/CameraShakeAsset`, `Nodes/Shakes/*`, `Math/PerlinNoise` | ADAPT | `epic/cam_shake.cpp` | Instances, single-instance rule, envelope, location and rotation Perlin shakes |

### 2.2 Shakes outside Gameplay Cameras

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `Engine/Source/Runtime/Engine/Private/Camera/CameraShakeBase.cpp` + `Classes/Camera/CameraShakeBase.h` | PORT (state, result application) | Blend-in/out weights, duration, play spaces, the ±89.9° pitch limit |
| `EngineCameras/Private/Shakes/{WaveOscillator,PerlinNoise,CompositeCameraShake,Simple}CameraShakePattern.cpp`, `DefaultCameraShakeBase.cpp` | ADAPT | Flattened to a list of oscillators per channel |
| `Engine/.../Camera/CameraShakeSourceComponent.cpp` | PORT (`GetAttenuationFactor`) | World shake sources: inner/outer radius, linear or quadratic |

`FMath::PerlinNoise1D` (used by the engine-camera Perlin pattern) lives in `Core`, which was not fetched; **unverified**. We use Gameplay Cameras' own `Math/PerlinNoise` for every Perlin shake.

### 2.3 Engine side

Unity package `com.twest.ages.camera`: all our own C# (section 7). No C# is ported, so there is no `EpicDerived/` folder in the package.

---

## 3. Folders

```
native/systems/camera/
  CMakeLists.txt                          A
  include/ages/ages_camera.h              ours (public contract, MIT)
  epic/internal/ages/epic/ages_camera_epic.h   ours (derived contract)
  epic/cam_{pose,interp,blend,stack,transition,system,nodes,input}.cpp   A
  epic/cam_{collision,framing,shake}.cpp    B
  src/cam_{plugin,cook,asset,view,frame,state,debug,math}.cpp   C (our code, MIT; math: A)
  tests/                                  C (one file per topic; A and B list the cases)
native/hosts/cli/scenarios_camera.c       C
native/tests/headers/camera_headers_check.c, check_camera_headers.sh   ours
Packages/com.twest.ages.camera/           D
```

`CMakeLists.txt` follows `sky`: `ages_add_system(camera ...)`, `epic/internal` on the include path, `m` linked on non-Windows.

---

## 4. Data model

**Handles:** `ages_camera_view` (one output camera: stacks, control rotation, shakes), `ages_camera_context` (one "who is asking": a pawn, a vehicle, a cutscene; belongs to a view), `ages_camera_shake` (a running shake), `ages_camera_source` (a world shake emitter).

**Camera set** (asset, host-chosen 64-bit id): `rigs` (name, layer, tags, initial orientation, node range, enter and exit transition ranges), `nodes` (type, flags, 4 ints, 24 floats, up to 4 parameters bound to variables), `transitions` (conditions plus blend), `shakes` and `oscillators`, `rules` (director). Described by `ages_camera_set_desc`, cooked by `set_cook`, registered by `asset_register`. Blobs are untrusted: every index, count and float is checked on registration.

**Layers** (as UE's default root node): *Base* (persistent, runs first), *Main* (transient blend stack: the gameplay rig and its transitions), *Global* (persistent, on the blended pose), *Visual* (persistent; shakes). Persistent layers apply their rigs in sequence to the running pose; main-layer entries each evaluate their own pose and are then blended oldest to newest.

**Variables:** `float`, `bool`, `vec2`, `vec3`, `rotation`, identified by name id, held per view with per-context overrides. Node parameters bind to them. Built-ins: `ages.control_rotation`, `ages.look_input`, `ages.move_input`.

**Rotation convention.** Yaw about `space.up`, positive turns `forward` toward `right`. Pitch about the yawed right axis, positive looks up. Roll about the yawed and pitched forward, positive drops the right side. `rotation` in the ABI is always `ages_vec3 {yaw, pitch, roll}` in radians for authored values and accumulated input, and `ages_quat` for poses. A space-invariance test (section 8) holds this across a left-handed Y-up and a right-handed Z-up space.

**Units.** Distances are host units. `default_*` values are UE's converted from centimetres through `meters_per_unit`. Lens values keep their own units (mm, f-stop, 1/s, ISO).

---

## 5. C ABI

System name `camera`, API 1.0, state schema 1. Capabilities `STATE_SAVE | BATCH_JOBS | DETERMINISTIC | DEBUG_SNAPSHOT`. The header is the contract; this section explains it.

| Group | Entry points | Thread |
|---|---|---|
| Defaults and cooking | `default_node`, `default_transition`, `default_shake`, `set_cook` | ANY / MAIN |
| Assets | `asset_register`, `asset_unregister` | MAIN |
| Views | `view_create`, `view_destroy`, `view_reset`, `view_activate_rig`, `view_deactivate_rig`, `view_set_control_rotation` | MAIN |
| Contexts | `context_create`, `context_destroy`, `contexts_update`, `variables_write` | MAIN |
| Shakes | `shake_start`, `shake_stop`, `source_create`, `source_destroy`, `sources_update` | MAIN |
| Frame | `frame_begin`, `evaluate_range`, `queries_read`, `queries_submit`, `resolve_range`, `frame_end` | MAIN / RANGE |
| Reading | `poses_read`, `control_rotation_read`, `debug_stack`, `debug_framing` | READ |

### 5.1 Frame contract

```
MAIN   queries_submit(results of last frame's queries)
MAIN   contexts_update, variables_write, sources_update
MAIN   frame_begin(dt, views[n])         director picks rigs, pushes transitions
RANGE  evaluate_range(0..n)              base, main, global up to the first same-frame collision node
MAIN   queries_read(SAME_FRAME) -> host casts -> queries_submit        (skip if the count is 0)
RANGE  resolve_range(0..n)               remaining global nodes, visual layer, shakes, final pose
MAIN   frame_end(poses[n], events)
MAIN   queries_read(NEXT_FRAME) -> host casts any time before the next queries_submit
```

A query is a sphere sweep from the safe position to the wanted camera position. A result is the hit fraction along the sweep, or a miss. A query with no result by the next frame counts as a miss. `dt == 0` re-evaluates without advancing time.

### 5.2 Validation and errors

Bad handles give `AGES_ERR_INVALID_HANDLE`; NaN or infinite inputs give `AGES_ERR_INVALID_ARG` and leave the old value; unknown rig or shake names give `AGES_ERR_NOT_FOUND`. System code: `AGES_CAMERA_ERR_FRAME_ORDER` (-100) for a frame call out of order.

### 5.3 Limits

`max_views` 64, `max_contexts` 16 per view, `max_stack_entries` 8 per layer (the oldest is dropped), `max_shakes` 32 per view, `max_sources` 256, `max_nodes` 32 per rig, `max_queries` 16 per view.

---

## 6. State and hot-swap

Chunks: `CAMV` views (control rotation, variables, stack entries with their per-node POD state and blend progress), `CAMX` contexts, `CAMS` shakes and sources. Assets are not in the state: the host re-registers them first (ARCHITECTURE section 3 step 4). Each stack entry stores asset id, rig name id and the rig's layout hash; if the re-registered rig differs, that entry restarts its node state but keeps its blend progress. Frames never straddle a swap: the binding completes jobs and calls `frame_end` before swapping.

---

## 7. Unity binding (`com.twest.ages.camera`)

**Runtime** (`Ages.Cameras`): generated bindings; `AgesCameraWorld` (system handle, PlayerLoop frame, jobs); `AgesCameraBrain` on a Unity `Camera` (one view; applies position, rotation, vertical FOV or physical properties, clip planes; optional `Volume` weights per rig); `AgesCameraSubject` on a target (camera set, priority, pivot transform, variables); `AgesCameraSubject.targets` (framing target: radius, weight); `AgesCameraShakeEmitter`; `AgesCameraInput` (Input System actions into look/move variables). Collision uses `SpherecastCommand` batches, each query's `layer_mask` mapped to a `LayerMask`; the brain ignores colliders under its own context.

**Order in the frame:** after animation and character movement, before rendering (`LateUpdate`-time PlayerLoop step), so the camera sees this frame's targets.

**Authoring:** `AgesCameraSet` ScriptableObject holding rigs (`[SerializeReference]` node lists), transitions, shakes and director rules, cooked on save through `set_cook`.

**Editor tools** (`docs/EDITOR-UX.md`; UI Toolkit, `com.twest.ages.editor` controls, no modal dialogs):

| Tool | Content |
|---|---|
| `Window/AGES/Camera/Camera Set Editor` | Rig list; node stack of the selected rig with the type-picker list, drag to reorder, inline issues with fix buttons; a Transitions tab as a from/to table with a blend curve preview; Shakes tab with a `PlotView` of each channel and a Play button on the Scene view camera |
| `Window/AGES/Camera/Camera Debugger` | `HandlePicker` for the brain; live blend stack with weights, `TimelineStrip` of rig activations and shakes, `PlotView` of blend factor and collision push; `NativeLibraryStatus` chip |
| Scene view overlay | Boom arm, safe position, sweep and hit, shake source radii (draggable handles with Undo) |
| Game view overlay | Dead and soft framing zones and target screen points (Play mode, from `debug_framing`) |
| Inspectors, menus, icons | `AgesInspector` for every type; `GameObject/AGES/Camera/{Camera Brain, Follow Context, Shake Source}`; `Assets/Create/AGES/Camera/Camera Set`; `[AgesTool]` entries for the hub |
| `Tools/AGES/Camera/Validate All` | Section 9 |

No graph editor: a rig is an ordered list, and a list shows it better than wires.

---

## 8. Tests (native; not run yet)

ctests `ages_camera_<name>`: `damper_reference` (against closed-form values), `blend_curves`, `blend_stack` (push, interrupt, pop, freeze), `transitions` (matching order), `director_priority`, `space_invariance`, `boom_arm`, `input_rotation` (limits, wrap), `framing`, `collision` (push, pull, same-frame vs next-frame), `shakes` (blend weights, duration, play spaces, attenuation), `frame_order`, `range_split` (results independent of the split), `state_roundtrip`, `fuzz_asset`, `fuzz_state`, `validation`. CLI scenario `camera`: a scripted chase with transitions, shakes and a fake wall, for `swaptest` and a golden pose hash. Header check script as for `sky`.

## 9. Validator (Unity)

`Ages.Cameras.Editor.CameraValidator`: `Tools/AGES/Camera/Validate All`, and `RunBatch` for `-executeMethod`, which logs `AGES-PASS camera <item>` or `AGES-FAIL camera <item>: <reason>`. Items: generated binding sizes match; library loads and reports API 1.0; every `AgesCameraSet` cooks; rules and transitions name existing rigs; a brain's camera has no other driver (including a Cinemachine brain, found by type name, without a package dependency); targets and layer masks sane; a headless play of the sample set gives the golden poses from the CLI scenario within 1e-4.

---

## 10. Dependencies

On `main`: `ages_core`, `ages_abi.h`/`ages_plugin.h`, the loader, `com.twest.ages` (hot-swap, system handle), `com.twest.ages.editor` (kit), `scripts/gen_bindings.py`. Optional and only in the sample: `hsm` (a machine choosing rigs), `move` (a character to follow). No system library is linked. Unity: Burst, Collections, Mathematics, Input System (optional, behind a version define).

---

## 11. Sources and licence


No `.tps` file is under any of these folders, so no third-party code or licence comes with the port (`CameraPhotography`'s Ansel front end is left out). Derived files go only in `epic/` with the standard AGES derived-file header and Epic's notices (ARCHITECTURE section 1a); our files are MIT and only `src/` includes the `epic/` header. Every ported file is listed in `docs/SOURCES.md` by the track that ports it. Names avoid Epic product names; "gameplay cameras", "rig" and "boom arm" are generic.

## 12. Risks and open decisions

1. **Cinemachine overlap** (SCOPE-ALL's top risk for this row). Recommendation: ship after M2 with a short "when to use which" page.
2. **Previous-frame collision** can clip for one frame on a fast turn. Same-frame mode exists for the global layer; the sample uses it.
3. **Patents:** none known for these techniques; the EULA grants no express patent licence (SCOPE-ALL section 2.1).
4. **No engine reference run:** tests check our reading of the source, not UE's output.
