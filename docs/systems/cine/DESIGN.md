# Cinematics: design (ages_cine)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **cine**. It evaluates authored cinematic sequences: keyed curves, tracks and sections, blending, nested sequences, events, camera cuts, animation and audio cues, and state restore.

| Header | Who | What it is |
|---|---|---|
| `native/systems/cine/include/ages/ages_cine.h` | public ABI (our code, MIT) | Cook descriptors, asset and player API, output slots, lifecycle records, state |
| `native/systems/cine/epic/internal/ages/epic/ages_cine_epic.h` | internal, derived (EULA only) | C declarations of the ported maths: curves, tangents, easing, blend combine, time transforms |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (section 12).

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| What is ported | The **maths and rules**, not the architecture. Curve evaluation, auto tangents, easing, blend combine, bias, nested time transforms and event sweep go in `epic/`. |
| What is ours | The asset format, the evaluator over flat arrays, players, state, ABI and bindings. UE's entity-component system, compiled evaluation field and UObject layer are **not** ported. |
| Evaluation shape | Cooking flattens a sequence tree into a flat section list with one fixed **output slot** per (binding, property). Evaluating a player writes into fixed offsets; no allocation per frame. |
| Frame | `advance` (MAIN) moves time and emits lifecycle records; the host answers captures with initial values; `evaluate` (RANGE) fills outputs; the host applies them. |
| Host work | Object lookup, applying properties, animation playback, audio playback, camera switching, event dispatch, saving values for restore. The library never sees a scene object. |
| Time | Integer ticks plus a subframe, at a rational tick rate per asset (default 24000/1). No float accumulation across frames. |
| Names | `ages_cine`, package `com.twest.ages.cine`, C# `Ages.Cine`. UI words: *Cinematic Sequence*, *Cinematic Player*, *Cinematic Editor*. The UE product term for its cinematic tool is never used in a name or in UI. |

## 1. Scope

### 1.1 In (version 1)

- **Channels:** float and double curves (constant, linear, cubic, weighted tangents; auto tangents; pre and post extrapolation: constant, linear, cycle, cycle with offset, oscillate, none), bool, integer, byte/enum, name (string and object references as name ids), event, audio trigger.
- **Sections:** range, row priority (blending order), ease in and out (built-in curve family), manual weight channel, blend type (absolute, relative, additive, additive from base, override), completion mode (keep or restore), active flag.
- **Tracks:** transform, float, double, bool, integer, byte, vector, color, visibility, activation (spawn), skeletal animation, audio, camera cut, event (trigger and repeater), fade, time dilation, nested sequence, shots (a nested sequence track with exclusive rows).
- **Blending:** weighted absolute average with ramp from the initial value, relative, additive, override in priority order, hierarchical bias between sequence levels.
- **Nesting:** start offset, play rate, loop, first-loop offset, per-use binding overrides, bias.
- **Players:** play, pause, stop, jump, scrub, rate (negative plays backwards), loop and ping-pong, play range, finish behaviour, many players per world, hot-swap with state.
- **Animation:** per section clip time mapping (start and end offset, first-loop offset, play rate, reverse), weight, slot name, overlap crossfade; mixer layers with order, weight, additive and a host mask id.

### 1.2 Milestone 2

- Pre-roll and post-roll.
- Time warp curves (variable play rate inside a section or nested sequence).
- Attach track and path (spline) track.
- Quaternion rotation interpolation option for transforms.
- Explicit transition sections between clips (crossfade with its own curve). Inertial dead-blend transitions go through `ages_motion` on the host side.
- Importer from Unity Timeline assets.
- Perlin-noise channels.

### 1.3 Left out, and why

| Left out | Why |
|---|---|
| UE's entity manager, system graph, task scheduler, compiled data manager, evaluation templates | UObject and task-graph architecture. A flat evaluator is smaller and fits the ABI. |
| Material, material parameter collection, custom primitive data, particle tracks | The Unity binding drives these as ordinary float/vector/color properties; no separate library type. |
| Level visibility, data layer, console variable tracks | UE world concepts. Activation covers showing and hiding objects. |
| Camera shake tracks | Owned by the gameplay cameras system (SCOPE row 34). |
| Constraint tracks, bone matching, root-motion matching, animation mixer bake targets, the new animation framework targets | Bound to UE's animation runtime. Root motion is applied by the host's animation system. |
| Director blueprints, custom bindings with scripts | Events and C# replace them. |
| Spawnable object templates | The host instantiates prefabs on `SPAWN` and destroys them on `DESPAWN`. |
| Networked playback, burn-in, take recording, offline render pipeline | Netcode is per binding; the render pipeline is SCOPE row 53. |
| All editor modules | UObject and Slate code. The Unity editor tools are our own. |

## 2. What is ported from where

Paths are under `Engine/Source/Runtime/` unless they start with `Plugins/`. "Ported" says what the derived file holds.

| Our derived file (`native/systems/cine/epic/`) | UE 5.9 source | Ported |
|---|---|---|
| `cine_curve.cpp` | `MovieScene/Private/Channels/MovieSceneCurveChannelImpl.cpp`, `MovieSceneInterpolation.cpp`, `MovieScene/Public/Channels/MovieSceneChannel.h`, `Engine/Public/Curves/CurveEvaluation.h`, `Engine/Private/Curves/CurveEvaluation.cpp` | cycling, extrapolation, constant/linear/cubic/weighted segments, cubic solver |
| `cine_tangents.cpp` | `MovieSceneCurveChannelImpl.cpp` | auto, smart-auto and linear tangents (default mode 2) |
| `cine_channels.cpp` | `MovieScene/Private/Channels/MovieScene{Bool,Byte,Integer}Channel.cpp` | stepped channels and defaults |
| `cine_easing.cpp` | `MovieScene/Private/Generators/MovieSceneEasingCurves.cpp`, `Private/MovieSceneSection.cpp` | built-in easing functions and the section ease weight |
| `cine_blend.cpp` | `MovieSceneTracks/Private/Systems/MovieScenePiecewiseDoubleBlenderSystem.cpp` | absolute, relative, additive and override combine, with and without an initial value |
| `cine_time.cpp` | `MovieScene/Private/Sections/MovieSceneSectionTimingParameters.cpp`, `MovieSceneSubSection.cpp`, `Private/Variants/MovieSceneTimeWarpVariantPayloads.cpp` | sub-sequence transform: offsets, rate, loop |
| `cine_events.cpp` | `MovieSceneTracks/Private/Evaluation/MovieSceneEventTemplate.cpp`, `Private/Systems/MovieSceneEventSystems.cpp` | swept keys in play order |
| `cine_anim.cpp` | `MovieSceneTracks/Private/Sections/MovieSceneSkeletalAnimationSection.cpp`, `MovieScene/Private/Sections/MovieSceneSectionTimingParameters.cpp` | clip time: offsets, rate, loop, reverse |

Stepped channels follow the MovieScene blender rules in `cine_blend.cpp` (`MovieScenePiecewise{Bool,Integer,Byte,Enum}BlenderSystem.cpp`): bool, visibility and activation OR their contributors and ignore weight; integer blends like a float (absolute average, relative from the initial value, additive, additive from base) with each weighted contribution and the result truncated to an integer; byte, enum and name step to the highest-order section, and a section still at zero weight (easing in) does not count yet. Override sections on an integer channel replace or lerp, truncated.

Not ported yet: the anim mixer's layer weighting (`Plugins/Experimental/MovieSceneAnimMixer`).

Deliberate differences from UE:

- `NONE` extrapolation gives no value; UE's curve evaluator falls through to the cycled lookup.
- Animation looping is the clip's flag; UE infers it from the section length.
- Reverse playback of a trimmed clip mirrors inside the used part, so the time stays inside the clip.
- The smoothstep "Cubic" easing shapes, custom curve assets, time warp and negative sub-sequence rates are not provided.

`LevelSequence` (`LevelSequence/Public/LevelSequenceBindingReference.h`, `LevelSequencePlayer.cpp`, `MovieScene/Private/MovieSceneSequencePlayer.cpp`) is **read for behaviour only** (player verbs, finish and loop rules); our player and bindings are our own.

No `.tps` file was found under the four cine folders.

## 3. Rules the port must keep

Confirmed from the 5.9.0 source:

1. **Linear then cubic:** with the default setting, a linear key followed by a cubic key is evaluated as cubic with linear tangents.
2. **Absolute blend with partial weight:** if the total absolute weight is strictly between 0 and 1, the initial value contributes with weight `1 - w`; the sum of absolute and relative values is then divided by the total weight.
3. **Relative** values add the initial value times their weight before normalising.
4. **Additive** and additive-from-base add on top; with no absolute or relative contribution the result is initial + additive.
5. **Override** entries apply after the above, in blending order: weight >= 1 replaces, else lerps.
6. **Easing weight** is `ease_in(t) * ease_out(t)`, ease-out measured back from the exclusive end; the default curve is cubic in-out.
7. **Events** are sorted by time in the play direction, and triggered after the evaluation state is cleared (so a callback may call play again).
8. **Cycling** keeps integer tick arithmetic; a zero-length cycle evaluates at the last key.

## 4. Library design

### 4.1 Objects

- **Sequence asset:** an immutable blob cooked from flat descriptor arrays (`ages_cine_sequence_desc`): bindings, tracks, sections, channels, keys, event keys, clips, sub-sequence uses. Registered under a host-chosen 64-bit id. Sub-sequences are named by content hash (as for animation assets).
- **Linked form:** when all referenced sub-sequences are registered, the library builds the flat section list and the slot table. Missing or cyclic references give `AGES_CINE_ERR_UNLINKED` / `AGES_CINE_ERR_CYCLE`. Depth limit 16.
- **Player:** one playback of one asset: time, rate, loop mode, active slots, captured initial values.

### 4.2 Output slots

A slot is one (resolved binding, property id) pair, or one master channel (camera cut, fade, time dilation). Each has a kind, a value type, a component count and an offset into the player's value array. The table is fixed per linked asset, so the host builds its appliers once.

| Slot kind | Output |
|---|---|
| value, transform, color, vector | doubles at `value_offset`; transform is 9: position, rotation in degrees (Euler, host order), scale. A component with no keys and no default is left at the initial value. |
| bool, visibility, activation, integer, byte, name | one double |
| animation, audio | up to `AGES_CINE_MAX_SAMPLES` samples (clip id, time, weight, rate) |
| camera cut | up to 2 samples whose clip id is the camera binding, weights from easing |

Each slot also reports flags: written this frame, restore requested.

### 4.3 Frame

1. `advance(dt)` (MAIN): for every playing player, move time, apply loop and finish rules, decide which slots became active or inactive, sweep events, and write **records** (capture, restore, event, spawn, despawn, camera cut, looped, finished) into the host's buffer. If the buffer is too small nothing changes and the required count is returned.
2. The host answers each capture with `player_set_initial`.
3. `evaluate(batch, begin, end)` (RANGE): per player, evaluate the active sections, blend per slot, write values and samples.
4. The host applies outputs, restores saved values, dispatches events.

`player_set_time(..., JUMP | SCRUB)` marks the player so the next `advance` produces the right captures and restores; jumps fire no skipped events, scrubbing fires events only if the player asks for it.

### 4.4 State and hot-swap

State chunks: `CNPL` (players: handle, asset id, tick, subframe, rate, status, loop count, active slot bits, initial values). Assets are re-registered by the host and re-linked on demand. State schema 1. Handles survive a swap. `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC`.

### 4.5 Untrusted input

Asset blobs and state are validated in full: counts, offsets, tick order, finite numbers, binding and sub indices, recursion depth, total flattened section count (cap 65536).

## 5. C ABI

See the header. Table `ages_cine_api`: `sequence_cook`, `asset_register`, `asset_unregister`, `asset_info`, `asset_slots`, `asset_bindings`, `player_create`, `player_destroy`, `player_play`, `player_pause`, `player_stop`, `player_set_time`, `player_set_initial`, `player_get_initial`, `advance`, `evaluate` (RANGE), `player_info`, `player_sections` (debugger), `curve_evaluate` and `curve_auto_tangents` (editor).

Library limits (also from `query`): `max_players` 4096, `max_assets` 4096, `max_slots` 4096 per asset, `max_depth` 16, `max_samples` 8 per slot.

## 6. Dependencies

| On `main` | Use |
|---|---|
| `ages_abi.h`, `ages_plugin.h`, `ages_core`, loader | required |
| `ages_anim_types.h` | `ages_asset_header`, `ages_asset_id` |
| `com.twest.ages`, `com.twest.ages.editor` | required by the Unity package |
| `com.unity.burst`, `collections`, `mathematics` | required by the Unity package |
| `ages_anim`, `ages_retarget`, `ages_motion` | optional, host side only, never linked |

## 7. Unity binding (`Packages/com.twest.ages.cine`)

**Assets and components**

- `CinematicSequence` (ScriptableObject): bindings (name, expected type), tracks, sections, channels with keys, nested sequence references, tick rate and display rate. Cooked to bytes on save (`CookStatusView`).
- `CinematicPlayer` (component): sequence, binding table (binding name to scene object, or prefab for spawned ones), play on enable, rate, loop mode, finish behaviour; C# API `Play`, `Pause`, `Stop`, `SetTime`, events `Started`, `Finished`, `EventFired`.
- `CinematicEventReceiver`: maps event names to `UnityEvent`s.

**Runtime**

- `CinematicWorld` owns the system handle and runs the frame of section 4.3 for all players; `evaluate` runs in a job.
- Appliers: transforms through `TransformAccessArray`; active state; `Light`, `Camera` and material (`MaterialPropertyBlock`) properties; user types through `ICinematicPropertyTarget`. No reflection on the per-frame path.
- Animation: one `PlayableGraph` per animated object (`AnimationLayerMixerPlayable` of `AnimationClipPlayable`s, time set each frame; avatar masks from the layer's mask id).
- Audio: pooled `AudioSource`s scheduled from the samples.
- Camera cuts: enable the heavier camera; during an eased cut its pose and field of view are moved toward the other camera by that camera's weight, and the authored pose is restored at the start of the next frame (no extra output camera, so any render pipeline setup on the camera applies).
- Fade: the master fade track's value is the opacity of a full-screen cover drawn by the world after the scene; the colour is a player field.
- Restore: the binding saves each captured value and writes it back on `RESTORE`, `Stop` and component disable.

**Editor** (`docs/EDITOR-UX.md`; all windows derive from `AgesWindow`, inspectors from `AgesInspector`)

| Tool | Where | Content |
|---|---|---|
| Cinematic Editor | `Window/AGES/Cinematics/Cinematic Editor`; double-click an asset | binding and track tree, section lanes on `TimelineStrip`, curve view with tangent handles, record from the Scene view, scrub preview with restore on exit, drag objects, clips and audio onto lanes |
| Cinematic Debugger | `Window/AGES/Cinematics/Cinematic Debugger` | players, time, active sections and weights, slot values, event log, hot-swap chip |
| Inspectors | `CinematicSequence`, `CinematicPlayer` | bindings with validation and fixes |
| Menus | `Assets/Create/AGES/Cinematics/Cinematic Sequence`, `GameObject/AGES/Cinematics/Cinematic Player`, `Tools/AGES/Cinematics/Validate All` | |
| Shortcuts | `AGES/Cinematics/*` | play/pause, previous/next key, add key, set range in/out |
| Overlay | Scene view | camera path and cut markers of the previewed sequence |

Validation issues: unresolved binding, missing clip or camera, empty or inverted range, nested cycle, camera cut gap, unsorted keys, asset not linked.

Overlap with Unity Timeline is real (SCOPE row 37): the value is deterministic, engine-neutral evaluation, UE-style blending and restore rules, and many cheap players. The package does not depend on `com.unity.timeline`.

## 8. Tests

Native (`native/systems/cine/tests/`, ctest `ages_cine_<name>`): `curve_eval`, `tangents`, `extrapolation`, `easing`, `blend_rules` (section 3, one case per rule), `time_nested`, `events_sweep` (forward, backward, loop, jump), `player_lifecycle` (captures and restores), `cook_validate`, `anim_mapping`, `state_roundtrip`, `fuzz_asset`, `fuzz_state`. CLI scenario `cine` for swap tests. Header check `native/tests/headers/check_cine_headers.sh`.

Unity package tests (`Tests/EditMode`, `Tests/PlayMode`): cooking (hash stability, event names, nested sequences, cycle refused), issue fixes, the validator, fade values, eased camera blend poses, event and finished callbacks. Unity: EditMode validator `Ages.Cine.Tests.CineValidator.Run` printing `AGES-PASS`/`AGES-FAIL`: layout dump against bindings, cook and evaluate a built sequence, restore on stop, nested loop, events once, editor audit (`AgesEditorAudit`), windows open (`AgesWindowCapture.OpenEachWindow`), undo.

## 9. Licence

Ported files go only in `native/systems/cine/epic/` with the ARCHITECTURE section 1a header and Epic's notices. Everything else is MIT. No C# is ported. The package ships the EULA, the fork notice and the acceptance rules like the other packages with derived code. No third-party libraries.

## 10. Risks

| Risk | Mitigation |
|---|---|
| XL system; the version 1 subset is still large | Milestones above; curves and blending first |
| Scene object bindings differ per engine | The library only knows binding indices |
| Initial-value round trip adds one step per activation | Captures happen only when a slot becomes active |
| UE behaviour spread over many ECS systems | Port rule by rule (section 3), one test per rule |
| Animation mixer is experimental in 5.9 and unread in depth | Only layer weights and time mapping in version 1 |

## 11. Open questions

1. Should rotation default to Euler (as UE) or quaternion for Unity users? Version 1: Euler.
2. Timeline import: wanted in milestone 1? Planned for milestone 2.

## 12. Source on disk

The full UE 5.9.0-release source (`Engine/Source`, `Engine/Plugins`, `Engine/Shaders`; third-party code and binary assets excluded) is in the local UE 5.9.0 source tree, from commit `3eff677`. Nothing needs fetching.
