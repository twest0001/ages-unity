# Input mapping: design (`ages_input`)

Awesome Game Engine Systems (AGES), system **input**. Input mapping in the style of UE 5.9's input plugin: named actions with typed values, prioritised mapping contexts, composable modifiers and triggers, chords, input-mode filtering, player key remapping with profiles and conflict checks.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, `Engine/Plugins/EnhancedInput` (§13).

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

| Contract | Licence | What it is |
|---|---|---|
| `native/systems/input/include/ages/ages_input.h` | ours (MIT) | Public C ABI: keys, asset blobs, players, events, remapping, function table |
| `native/systems/input/epic/internal/ages/epic/ages_input_epic.h` | derived (EULA only) | Internal C++ runtime structures and functions of the ported algorithms; the seam between both halves |
| `native/systems/input/CMakeLists.txt` | ours | Globs `src/`, `tests/`; `epic/` is added by `ages_add_system` |

## 0. Decisions

1. **The library never reads a device.** The host registers *keys* (a 32-bit id with a value type and flags) and submits key events. A key id is `ages_name_id` of a path such as `keyboard/w` or `gamepad/leftStick`. This keeps the library engine-neutral and makes replay and tests trivial.
2. **MAIN only, no RANGE phases.** A frame is a few hundred mappings over 1–8 players: microseconds. `update` evaluates every player in id order on the calling thread. (Same call as `sky`.)
3. **Events are pulled.** `update` fills an internal event list; the host reads it with `events` and dispatches its own delegates. No callbacks into managed code.
4. **Actions and contexts are host-registered assets** (blobs with host-chosen 32-bit ids), so a hot-swap re-registers them before `state_load` (ARCHITECTURE §3 step 4).
5. **Real (undilated) seconds** go into `update`. Time dilation is a per-player parameter used only by triggers that ask for it. The one wall-clock read in UE (repeated tap) becomes the player's accumulated time.
6. **Not marked deterministic** in v1: response curves and easing use `pow` and trigonometry from libm. Netcode should send action values, not raw keys.
7. **Names:** package `com.twest.ages.input`, library `ages_input`, C# namespace **`Ages.InputMapping`** (`Ages.Input` would shadow `UnityEngine.Input` inside every `Ages.*` namespace).

## 1. Why it is worth porting (overlap with Unity's Input System)

The Input System stays the device layer. AGES adds the part on top that it lacks or has only partly:

| Feature | Input System | AGES input |
|---|---|---|
| Prioritised context stack, a higher context consuming a key | action maps can be enabled together; no priority | yes |
| Per-binding **and** per-action modifier and trigger chains | processors and interactions | yes, with ordering rules, plus accumulation (highest magnitude or sum) |
| Chorded actions that also block the unchorded mapping | binding-level shortcut handling | action-level chords with implicit blockers |
| Event model | started / performed / canceled | started / ongoing / triggered / canceled / completed, with elapsed times |
| Input modes (tag query filters a context) | no | yes |
| Key remapping profiles and "what would this key collide with" | rebinding and override JSON | named mappable slots, profiles, conflict query |
| Injection for UI buttons, bots, tests | state events | inject by action |

## 2. Scope and milestones

| M | Content |
|---|---|
| M1 | Value types, all modifiers, all triggers, trigger state tracker, one player, action and context blobs, context stack with consumption, `update`, events |
| M2 | Chords (ordering, blockers), accumulation, rebuild with state carry-over, ignore-held-keys, flush, injection, AnyKey, virtual keys, input-mode filtering |
| M3 | Profiles, remaps, conflict query, remap blob, state save/load (hot-swap) |
| M4 | Tests, CLI scenario, header check, bindings entry, fuzz |
| M5 | Unity package: assets, device reader, player component, inspectors, debugger window, remap sample, validator |

## 3. Port map

**PORT** algorithm moved into `epic/` with engine types removed. **ADAPT** ported but restructured. **OWN** our code. **SKIP** not used. Paths are under `Engine/Plugins/EnhancedInput/Source/EnhancedInput/`.

| UE 5.9 source | Lines | Decision | What comes over |
|---|---|---|---|
| `Public/InputActionValue.h` | 228 | PORT | Four value types, type clipping, magnitude, promotion by max |
| `Private/InputTriggers.cpp`, `Public/InputTriggers.h` | 537+617 | PORT | Down, Pressed, Released, Hold, HoldAndRelease, Tap, RepeatedTap, Pulse, ChordAction, ChordBlocker; actuation threshold; reinstancing state. **Combo is deprecated in 5.8: SKIP** |
| `Private/InputModifiers.cpp`, `Public/InputModifiers.h` | 506+428 | PORT | DeadZone (axial, radial, unscaled radial), Scalar, ScaleByDeltaTime, Negate, Smooth, SmoothDelta (all easing methods), ResponseCurve (exponential, user), FOVScaling, ToWorldSpace (through `ages_space`, §9), SwizzleAxis |
| `Private/InputAction.cpp`, `Public/InputAction.h` | 248+284 | PORT | `FTriggerStateTracker` (explicit / implicit / blocker), per-player action instance, elapsed and triggered times |
| `Private/EnhancedPlayerInput.cpp` | 1482 | ADAPT | `ReorderMappings`, `FinalizeMappingOrder` (chord topological sort), `ProcessActionMappingEvent`, the trigger-event transition table, `PrepareInputDelegatesForEvaluation`, key-down-previous bookkeeping, AnyKey, ignored keys, flush, injection. Input component delegate stacks → SKIP |
| `Private/EnhancedInputSubsystemInterface.cpp` | 1252 | ADAPT | Add/remove context (priority, registration counting), `RebuildControlMappings`, `InjectChordBlockers`, `QueryMapKeyInContextSet`, continuous injection. Platform redirects, forced input, debug → SKIP |
| `Public/InputMappingContext.h`, `EnhancedActionKeyMapping.h` + `.cpp` | ~700 | ADAPT | Mapping data, per-profile mapping overrides, input-mode filter, mapping equality for state carry-over |
| `Public/UserSettings/EnhancedInputUserSettings.h`, `.cpp` | 916+1981 | ADAPT (rules only) | Mappable name + slot rows, profiles, map / unmap / reset, the "same device class" match used when rebuilding. SaveGame, UObject and delegates → SKIP; persistence is our blob |
| `Public/InputMappingQuery.h` | 90 | PORT | Issue bits and the pre / same / post context rules |
| `Private/EnhancedInputComponent.cpp`, `EnhancedInputSubsystems.cpp`, `EnhancedInputWorldProcessor.cpp`, `EnhancedInputLibrary.cpp`, `EnhancedInputModule.cpp`, `*DelegateBinding*`, `*DeveloperSettings*`, `*PlatformSettings*`, `PlayerMappableInputConfig.*` (deprecated) | ~1.9k | SKIP | Engine object plumbing; the binding has components instead |
| `Source/InputBlueprintNodes/**`, `Source/InputEditor/**` | ~12k | SKIP | Blueprint nodes and Slate editor. Our editor is UI Toolkit (§8). The plugin's tests were **not** ported; ours are written from the behaviour |

No third-party notices (`.tps`) in the plugin.

### 3.1 Deliberate differences

| Difference | Why |
|---|---|
| No user-written (Blueprint/C++ subclass) modifiers or triggers in v1 | The set is a closed enum in the asset blob; a host can react to Started/Ongoing events or inject. A later `HOST` type would need a callback contract |
| Combo trigger omitted | Deprecated upstream |
| RepeatedTap's deadline is in accumulated update time | Upstream reads the wall clock; ours is deterministic and survives a save |
| A context that filters by input mode but has no query applies in every mode | Upstream's empty query matches nothing, so such a context never applies; here the query is optional data |
| Smooth counts samples on the current input | 5.9 counts them only once the average is non-zero, and sets the average only once there are samples, so its Smooth modifier never starts |
| Chord ordering within one context is a stable partition; a duplicate mapping keeps the higher-priority chains | Upstream's swap-removal order and overwrite look accidental |
| `bConsumesActionAndAxisMappings`, legacy axis properties | No legacy input system to consume |
| Injection carries no extra modifiers or triggers | The action's own chains apply; nothing in AGES needs more yet |
| Chord cycles are logged and ordered by action id | Upstream order is hash-map order; ours is stable |
| FOV is radians, from `player_set_params` | ABI angle convention; UE reads its player camera |
| Each default mapping owns one remap slot (name, device class, ordinal); a remap record names the class | Upstream hands every key of a row to every default mapping of that name, so one mapping's modifiers reach another's key |

## 4. Folders

```
native/systems/input/
  CMakeLists.txt
  include/ages/ages_input.h
  epic/internal/ages/epic/ages_input_epic.h    runtime structs (A owns, B reads)
  epic/input_value.cpp input_modifiers.cpp input_triggers.cpp input_eval.cpp input_rebuild.cpp   (A)
  epic/input_profiles.cpp input_conflicts.cpp                                                     (B)
  src/input_plugin.cpp input_assets.cpp                                                           (A)
  src/input_remap.cpp input_state.cpp                                                             (B)
  tests/                                                                                          (C)
Packages/com.twest.ages.input/                                                                    (D)
```

## 5. C ABI (summary; the header is the truth)

| Group | Functions |
|---|---|
| Assets | `keys_register`, `action_register/unregister`, `context_register/unregister` |
| Players | `player_create/destroy`, `player_add_context`, `player_remove_context`, `player_clear_contexts`, `player_context_priority`, `player_set_mode`, `player_set_params`, `player_flush` |
| Frame | `player_submit`, `inject`, `inject_start`, `inject_stop`, `update`, `events` |
| Read | `action_state`, `action_states`, `mappings` |
| Remapping | `profile_set`, `remap_set`, `remap_clear`, `remap_reset`, `remaps`, `query_map_key`, `remaps_save`, `remaps_load` |

Frame contract:

1. `player_submit` any number of times (events keep their order), `inject` as needed.
2. `update(dt)`: applies pending context changes (rebuild), evaluates players in id order, clears per-frame key transitions and mouse deltas, replaces the event list.
3. `events` (READ) and the other READ calls until the next MAIN call.

Context changes are deferred to the next `update`, as upstream defers its rebuild, so calling them from an event handler is safe.

Validation: every blob is untrusted. Sizes, counts, offsets, enum values, referenced action ids and finite floats are checked at registration; a bad blob returns `AGES_ERR_CORRUPT_DATA` and registers nothing.

## 6. Threading

Every function is MAIN except `events`, `action_state`, `action_states`, `mappings` and `query_map_key`, which are READ. No RANGE, no AUDIO, no `parallel_for`. Capabilities: `AGES_CAP_STATE_SAVE | AGES_CAP_DEBUG_SNAPSHOT`.

## 7. Hot-swap state (schema 1)

Assets (keys, actions, contexts) are re-registered by the host and are **not** saved.

| Chunk | Content |
|---|---|
| `INPG` | handle pool of players |
| `INPP` (one per player) | applied contexts (id, priority, registration count), mode tags, params, profile, accumulated time, key states, ignored keys, continuous injections, AnyKey substitute |
| `INPR` | remap overrides |
| `INPA` | per action instance: last trigger state, elapsed and triggered times, value, action-level trigger and modifier state |
| `INPM` | per resolved mapping: action id, key id, type signature, trigger and modifier state |

`state_load` restores players, rebuilds mappings from the contexts, then matches saved mapping state by (action, key, modifier types, trigger types): the same rule the rebuild uses for carry-over. So a key held across a swap does not fire Pressed again and a Hold does not restart. State that no longer matches is dropped.

The same `INPR` chunk, alone in its own container, is the `remaps_save` blob for save games.

## 8. Unity binding (`com.twest.ages.input`)

Depends on `com.twest.ages`, `com.twest.ages.editor`, `com.unity.inputsystem`, Burst, Collections, Mathematics.

**Runtime** (`Ages.InputMapping`):

| Type | Role |
|---|---|
| `AgesInputAction` (ScriptableObject) | value type, accumulation, flags, `[SerializeReference]` modifiers and triggers; cooks the action blob |
| `AgesInputContext` (ScriptableObject) | mappings (action, key path, mappable name, modifiers, triggers), profile overrides, mode query, registration mode; cooks the context blob |
| `AgesPlayerInput` (MonoBehaviour) | contexts with priorities, device pairing (all, or specific devices for local multiplayer), per-action `Started/Ongoing/Triggered/Canceled/Completed` events (C# and UnityEvent), `ReadValue<T>`, `AddContext/RemoveContext`, `Inject` |
| `AgesInputSystem` (static) | library handle, asset registration, key registry, one `update` per frame after the Input System's update and before scripts, event dispatch, hot-swap re-registration |
| `AgesInputDeviceReader` | polls only keys used by active contexts through `InputControl` paths; unprocessed values, so Input System processors do not double dead zones; press and release inside one frame both reported |
| `AgesInputRebinding` (and remap methods on `AgesPlayerInput`) | rebind flow ("press a key"), conflict list, save/load of the remap blob |

`ReadValue` follows upstream's default: it returns the evaluated value whatever the trigger state (upstream's old zero-unless-Triggered mode is not offered). Gate on the event or `WasTriggered` instead.

**Editor** (`docs/EDITOR-UX.md` rules 1–17 apply):

- Inspectors for both assets (`AgesInspector`): type-picker lists for modifiers and triggers, a key picker with search and **Listen**, per-mapping conflict issues with fixes, cook status.
- Previews: dead-zone and response-curve plots (`PlotView`); a trigger timing diagram on `TimelineStrip` for Hold, Tap and Pulse.
- `Window/AGES/Input Mapping/Input Debugger` (`AgesWindow`, `[AgesTool]`): player picker, context stack with priorities, resolved mappings in evaluation order with trigger state, action values, event timeline, key state, native log.
- `Assets/Create/AGES/Input Mapping/Action` and `…/Mapping Context`; `GameObject/AGES/Input Mapping/Input Player`.
- `Tools/AGES/Input Mapping/Validate All`; `Tools/AGES/Input Mapping/Import Input Actions Asset` (creates actions and a context from an `.inputactions` file; M5, optional).

Sample: `Assets/AgesSamples/Input/` (move and look, a hold-to-interact, a chord, a rebind screen).

## 9. Axes and units

Only **ToWorldSpace** cares about axes. For 3-D values, device X is right, Y is up and Z is forward, as upstream: it returns `right·x + up·y + forward·z` using `ages_space`; for 2-D values it swaps to (forward, right), the same as upstream, which is independent of the engine. Everything else is dimensionless or seconds; FOV is radians.

## 10. Dependencies on `main`

| Needs | For |
|---|---|
| `native/include/ages/ages_abi.h`, `ages_plugin.h`, `core/`, `loader/` | ABI, containers, handle pool, state blobs, hot-swap |
| `native/epic/tags/` (tag query evaluator) and the `tags` plugin (`ages_tags.h`) | input-mode filtering; the editor compiles queries with `tags` |
| `scripts/gen_bindings.py` (add `"input": ("input", "Ages.InputMapping")` to `SYSTEMS`) | C# bindings |
| `com.twest.ages`, `com.twest.ages.editor` | binding framework and editor kit |

No other system links to it. `move` and `ability` can be driven by its events from host code.

## 11. Tests and validator

**ctest** `ages_input_<name>` (`native/systems/input/tests/test_<name>.cpp`): `value`, `modifiers`, `triggers`, `tracker`, `events` (transition table), `contexts` (priority, consumption, registration counting), `chords` (ordering, blockers, chains, cycle), `accumulate`, `rebuild` (carry-over, held keys), `inject`, `mode`, `remap`, `conflicts`, `state_roundtrip`, `fuzz_blobs`, `abi_layout`.

**CLI** `ages_host_cli` scenario `input`: two players, scripted key timeline over 600 frames with context pushes and a remap; the observation hash is the event stream. `swaptest input` must match the uninterrupted hash.

**Header check** `native/tests/headers/check_input_headers.sh` → `AGES-PASS input headers`.

**Unity validator** `Ages.InputMapping.Tests.InputValidator.Run` (batch): `AGES-PASS` lines for layout (`layout_dump` against `UnsafeUtility.SizeOf`), cook round-trip, a simulated keyboard and gamepad through `InputSystem.QueueStateEvent`, hot-swap with a held key, `AgesEditorAudit.Print("com.twest.ages.input")`, `AgesWindowCapture.OpenEachWindow()`.

## 12. Licence and names

ARCHITECTURE §1a. Derived code only in `native/systems/input/epic/` (and `Runtime/EpicDerived/` if any C# is ever ported; none is planned). `LICENSE-UnrealEngine-EULA.md` ships in the package; `package.json` carries the fork notice. No Epic product names in identifiers or UI ("Enhanced Input" appears only in docs and SOURCES). Our code is MIT.

## 13. Sources

`Engine/Plugins/EnhancedInput` at the tag above (91 files).

Read for this design: `InputActionValue.h`, `InputTriggers.{h,cpp}`, `InputModifiers.{h,cpp}`, `InputAction.{h,cpp}` (runtime parts), `InputMappingContext.h`, `EnhancedActionKeyMapping.h`, `InputMappingQuery.h`, the evaluation parts of `EnhancedPlayerInput.cpp`, the context, rebuild, query and chord-blocker parts of `EnhancedInputSubsystemInterface.cpp`, and the key-query part of `EnhancedInputUserSettings.cpp`. Checked later the same morning against the full source tree: `InputMappingContext.cpp` (profile mappings, mode filter), mapping equality in `EnhancedActionKeyMapping.cpp`, the user settings' key query during a rebuild (which confirms the slot-rule difference in §3.1) and `FMath::Interp*`. The SKIP rows rest on file names.

## 14. Risks and open questions

| Risk | Mitigation |
|---|---|
| Behaviour drift from upstream in evaluation order (accumulation, tracker max, chord order) | Port line by line; tests named after each rule |
| Input System already does device-side processing | Read unprocessed values |
| Update ordering with the Input System's update mode (dynamic, fixed, manual) | The binding ticks in all three; fixed update is untested |
| Value is low if users only want rebinding | The pitch is contexts, triggers, chords and modes; the importer lowers the switching cost |
