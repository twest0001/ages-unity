# UI flow: design (ages_uiflow)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **uiflow**. It decides **which screen is active, which screen gets input, and which button prompts to show**. It draws nothing: the host's UI framework (UI Toolkit in Unity) draws.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**.

## 0. Decisions at a glance

1. **A flow state machine in a native library; widgets stay in the engine.** The library holds players, layers, screens (a tree of activatable nodes), action bindings, hold timers and the current input method. It writes **events**; the host applies them to its widgets.
2. **No callbacks into the host.** Every change queues an event that the host drains. So there is no re-entrancy, and a hot-swap never leaves a function pointer behind.
3. **Layer order replaces paint order.** UE picks the active root and the leafmost child by Slate paint layer. We have no renderer, so the order is (layer z-order, screen priority, activation sequence).
4. **Input arrives as opaque key ids.** The host maps its devices to `ages_name_id` of canonical names (`kb/escape`, `pad/south`) and says which device family sent them. The library hardcodes no key.
5. **No dependency on the input-mapping system** (row 36, `input`), which is not on `main`. Actions and their keys live in our own catalog blob. When `input` lands, an adapter can generate the catalog from its actions.
6. **Main thread only.** The work is tiny and tree-shaped. Every function is MAIN or READ; no RANGE entries, no `parallel_for`.
7. **Deterministic time.** Holds, transitions and thrash windows run on a clock advanced by `tick(dt)`, never `host->time_ns`.

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Players, layers (stack and queue), screens with nesting, activation and back handling, active-root and leaf selection, input config, focus restore tokens, events |
| M2 | Catalog, bindings (normal, persistent, priority, consume), input routing, hold and rollback, input-method detection, glyph lookup, action bar list |
| M3 | State save/load, tests, CLI scenario, bindings |
| M4 | Unity package: components, UI Toolkit action bar and glyph element, Input System adapter, editor tools, sample |
| M5 (later) | Selection groups and tab lists (`CommonButtonGroupBase`, `CommonTabListWidgetBase`), appended to the API as minor 1; adapter for `input` |

**Left out, and why**

| UE part | Why |
|---|---|
| Widgets: buttons, text and border styles, rich text, lazy image/widget, load guard, list/tree/tile views, numeric and date text, video player, rotator, carousel, switchers | UI Toolkit has its own widgets; these are Slate/UMG code with nothing portable |
| `CommonAnalogCursor` | The Input System already has a virtual mouse |
| Enhanced Input integration (mapping contexts, input mode tags, action injection) | Row 36 is a separate system |
| Action domains (`CommonInputActionDomain`) | Second routing hierarchy for split viewports; layers cover our cases |
| Multi-user fallthrough (`bSupportMultiUserInput`) | The host can route one event to a second player itself |
| `CommonUIVisibilitySubsystem`, hardware visibility borders | Host-side; the Unity track does it from the input-method event |
| Mouse capture and lock execution, cursor centring, key flush | Engine work; we only report the desired config |
| Editor settings, editor passthrough chords, UObject/reflection/serialisation | Editor and engine glue |

## 2. Port map

Paths are relative to `Engine/Plugins/Runtime/CommonUI/Source/`. **PORT** = behaviour ported into `epic/`; **ADAPT** = ported but restructured; **OWN** = our code. "Read" says whether we read the logic; a file marked "not read" is fetched but **unverified**, and the track that ports it must read it first.

| UE source | Decision | Milestone | Read | Behaviour taken |
|---|---|---|---|---|
| `CommonUI/Private/CommonActivatableWidget.cpp` + `.h` | PORT | M1 | cpp yes | Idempotent activate/deactivate; auto-activate; back handler registers a binding and by default deactivates; deactivation cancels holds |
| `CommonUI/Private/Widgets/CommonActivatableWidgetContainer.cpp` + `.h` | PORT | M1 | cpp yes | Stack and queue (§4.2), root content, transition then activate, input guard while transitioning |
| `CommonUI/Private/Input/UIActionRouterTypes.{h,cpp}` | PORT | M1, M2 | key functions | Tree of nodes, leafmost child, dispatch order, binding order by priority, hold/rollback, input config inheritance, focus restore |
| `CommonUI/Private/Input/CommonUIActionRouterBase.cpp` + `.h` | ADAPT | M1, M2 | `ProcessInput`, root selection, `GatherActiveBindings`, config apply | Persistent bindings first, active root, block game input in menu mode |
| `CommonUI/Public/Input/{UIActionBinding,UIActionBindingHandle,CommonUIInputTypes,CommonInputMode}.h`, `UITag.h` | ADAPT | M2 | partly | Binding fields, input modes, input config fields |
| `CommonUI/Private/Input/CommonBoundActionBar.cpp` | PORT | M2 | filter and comparator | Filter, dedupe, sort of action-bar entries |
| `CommonUI/Private/CommonActionWidget.cpp`, `CommonUITypes.{h,cpp}` | ADAPT | M2 | `GetIcon`, `GetInputTypeInfo` | Which key and glyph an action shows; action data table fields |
| `CommonInput/Private/CommonInputSubsystem.cpp` | PORT | M2 | set type, thrash, locks (bodies) | Input-method change, named locks, thrash protection |
| `CommonInput/Private/CommonInputPreprocessor.cpp` | ADAPT | M2 | yes | Which device activity counts, filtering by reason, ignore zero mouse deltas, gamepad-family detection |
| `CommonInput/Private/{CommonInputBaseTypes,CommonInputSettings}.cpp` | ADAPT | M2 | defaults only | Glyph (brush) data per device family; setting defaults |
| `CommonInput/Private/CommonInputActionDomain.cpp` | SKIP | — | — | §1 |
| `CommonUI/Private/{CommonTabListWidgetBase,Groups/CommonButtonGroupBase}.cpp` | PORT later | M5 | not read | Selection groups and tabs |
| `CommonUI/Private/CommonUIVisibilitySubsystem.cpp` | ENGINE | M4 | not read | Visibility by input type |

No `.tps` file was seen in the folders listed (row 35 of docs/dev/SCOPE-ALL.md says none); only the two `Source` folders above were listed, so the plugin root is unchecked.

## 3. Folders

```
native/systems/uiflow/
  CMakeLists.txt                       A creates, B and C append
  include/ages/ages_uiflow.h           ours: public ABI (our code, MIT)
  epic/internal/ages/epic/ages_uiflow_epic.h   ours: internal data model and A/B boundary (derived)
  epic/                                derived C++: A (flow_*.cpp), B (input_*.cpp)
  src/                                 our C++: A (plugin, handles, events), B (catalog), C (state)
  tests/                               C (A and B add their own unit tests)
native/hosts/cli/scenarios_uiflow.c    C
Packages/com.twest.ages.uiflow/        D
  Runtime/ Runtime/Generated/ Editor/ Tests/Editor/ Samples~/ Plugins/<os>/x86_64/
```

## 4. Behaviour

### 4.1 Objects
- **Player**: one per local user. Owns layers, bindings, input method, focus tokens and the event queue.
- **Layer**: an ordered container with a `z` value, kind **STACK** or **QUEUE**, and a transition duration. The host picks the layers (e.g. HUD, game menu, menu, modal).
- **Screen**: an activatable node. It is created detached, then pushed onto a layer or attached as a **child** of another screen (panels, tabs). It has flags, a priority, an optional desired input config and a host `user` value.
- **Binding**: an action bound to a screen, or persistent (owner 0).

### 4.2 Containers
- **Stack.** Push: the shown screen is deactivated but stays; after the transition the new top is activated. When the top deactivates, it is removed and the screen below activates again. Removing a covered screen releases it at once. Removing the top deactivates it. Clear releases everything above the root. A **root** screen, if set, is never removed.
- **Queue.** First in, first shown. Push onto an empty queue shows it at once; later pushes wait. When the shown one deactivates it is removed and the next is shown.
- **Released screens** raise `SCREEN_RELEASED`; the library never destroys a screen by itself (the host pools or destroys it).
- **Transitions.** With duration `d > 0`: old `DEACTIVATED`, `TRANSITION_BEGIN`, then after `d` of `tick` time `TRANSITION_END` and new `ACTIVATED`. The layer reports `input_guard` in between so the host can block pointer input. With `d = 0` it all happens in the call.

### 4.3 Which screen gets input
- A **root** is the shown, active screen of a layer. The **active root** is the one in the highest-`z` layer (UE: highest paint layer).
- The **leaf** is found from the active root: among active children that support activation focus, take the highest (priority, activation sequence), recursively.
- Only screens under the active root receive input. Persistent bindings always do.
- A `MODAL` flag (ours) on a layer's shown or incoming screen stops the layers below from becoming the active root, including while it is still transitioning in.
- On every leaf change: remember the host's focus token on the old leaf, emit `LEAF_CHANGED` with the new leaf's token, and recompute the input config.
- **Input config** = the leaf's desired config, else the nearest ancestor's, else the player's default (mode `ALL`, no capture). While no screen is active and a layer is transitioning, the applied config stays. Changes raise `INPUT_CONFIG_CHANGED`.

### 4.4 Input routing (one key event)
1. Update held keys. Record device activity (§4.6); a filtered device is swallowed.
2. **Holds** first: persistent bindings, then the tree. Result `HANDLED` stops. `GENERATE_PRESS` (released within 0.25 s and before the hold time) sends a synthetic press through step 3 first.
3. **Normal**: persistent bindings, then the tree, **children before parent**. A matching binding fires; if it consumes, stop.
4. Not handled: return `UNHANDLED`, or `BLOCK_GAME` when the active input mode is `MENU`.
A binding matches when the active input mode is `ALL` or equals the binding's mode (as UE: a binding set to `ALL` fires only in `ALL`), the key is one of its action's keys for any input type, and the event type matches. Within one screen, bindings run by priority (higher first), then bind order.

### 4.5 Hold actions
A mapping with `hold_time > 0` is a hold. Progress runs on `tick` (UE uses key repeat), so the host need not send repeats. At 1.0 the action fires once and progress returns to 0. On early release, progress rolls back over `rollback_time`, or resets if it is 0; pressing again resumes from the rolled-back point. Defaults: 0.75 s, rollback 0.

### 4.6 Input method
- Types: `KBM`, `GAMEPAD`, `TOUCH`. Key and pointer events report their type; a zero mouse delta is ignored.
- **Filters** (named reasons) block a type. **Locks** (named) force a type; with several, the highest of KBM < gamepad < touch wins.
- **Thrash protection:** more than 30 changes between KBM and gamepad, each within 3 s of the last, locks to KBM for 1 s.
- **Gamepad family:** the host reports a hardware name; catalog rules map it to a family id (`generic`, `ds`, `xbox`, ...), which selects glyphs.

### 4.7 Action bar
Active bindings (persistent, then the active tree) that are shown in the bar and have a key for the current input type, deduplicated by action id (we keep the first in dispatch order, so the bar shows the binding that would fire), sorted: non-back before back, then `nav_priority` ascending, then bind order. A change raises `ACTION_BAR_CHANGED` once per `tick` or call batch. (UE's comparator is not a strict ordering for back actions; ours is.)

## 5. C ABI

`native/systems/uiflow/include/ages/ages_uiflow.h`, system name `uiflow`, API 1.0, state schema 1. Groups: catalog; players, layers, screens; bindings; input (`input_key`, `input_pointer`, `input_hardware`, filters, locks, `tick`); queries (`player_info`, `screen_info`, `layer_info`, `action_bar`, `glyph`); `events_drain`.

- Handles: `ages_uiflow_player/layer/screen/binding`. Names: action ids, key ids, glyph ids and family ids are `ages_name_id`.
- Events are POD records (`ages_uiflow_event`), drained into a host buffer. Hosts drain after every input event and every tick; the queue is bounded (`AGES_UIFLOW_MAX_EVENTS`) and an overflow logs an error and sets `AGES_UIFLOW_PLAYER_EVENTS_LOST`.
- Errors: core codes plus `AGES_UIFLOW_ERR_CYCLE` (-100) and `AGES_UIFLOW_ERR_IN_LAYER` (-101).
- Capabilities: `STATE_SAVE | DETERMINISTIC`.

**State and hot-swap.** Catalogs are assets: the host re-registers them before `state_load`. The blob holds players, layers, screens, bindings, holds, input method and undrained events, so handles stay valid. Chunks `UFPL` (players, layers), `UFSC` (screens), `UFBD` (bindings, holds), `UFIN` (input method), `UFEV` (events).

## 6. Unity binding (`com.twest.ages.uiflow`)

- Depends on `com.twest.ages`, `com.twest.ages.editor`, `com.unity.inputsystem`, UI Toolkit. Namespace `Ages.UiFlow` (add the `uiflow` row to `SYSTEMS` in `scripts/gen_bindings.py`).
- **Components:** `AgesUiFlowPlayer` (one per user; owns the native player, creates layers from a list, pumps events at the start of the frame), `AgesScreen` (on a `UIDocument` root or a `VisualElement` factory: flags, config, back handling, `OnActivated`/`OnDeactivated` UnityEvents), `AgesActionBinding` (action → UnityEvent), `AgesVisibleForInput`.
- **UI Toolkit elements:** `ActionBar`, `ActionGlyph` (icon + label + hold ring).
- **Input adapter:** reads Input System device events, translates to key ids, calls `input_key`; applies `INPUT_CONFIG_CHANGED` to cursor visibility/lock and a `GameInputBlocked` property.
- **Focus:** keeps token → focused `VisualElement`; restores on `LEAF_CHANGED`, else focuses the screen's default element.
- **Assets:** `UiActionSet` (actions and keys per input type), `UiGlyphSet` (per family), `UiLayerSetup`; cooked into one catalog blob.

### 6.1 Editor windows (`docs/EDITOR-UX.md`)
| Window / tool | Menu | Content |
|---|---|---|
| **UI Flow Debugger** (`AgesWindow`, `[AgesTool]`) | `Window/AGES/UI Flow/Debugger` | Layer stacks with the active root and leaf marked, each screen's bindings, input method and config, event log, `NativeLibraryStatus` |
| **Action Catalog** (`AgesWindow`) | `Window/AGES/UI Flow/Action Catalog` | Table of actions × input type with glyph previews, search, issue list |
| Inspectors | — | `AgesInspector` for every component and asset; cook status |
| Validation | inline + `Tools/AGES/UI Flow/Validate All` | Action with no key for a type, missing glyph, duplicate action id, two default back actions, screen without a focusable element, each with a fix |
| Creation | `Assets/Create/AGES/UI Flow/…`, `GameObject/AGES/UI Flow/…` | Assets and a ready-made player with four layers |

Graph editor: none.

## 7. Tests and validator

**Native (one ctest per file, `ages_uiflow_test_{flow,input,state,session}`),** covering: stack, queue, transition, nesting and leaf, back (written, `tests/test_flow.cpp`); routing order, consume and priority, persistent, input mode, holds, generate press, thrash, filters and locks, gamepad family, action bar, catalog fuzz (B); state round trip and fuzz (C).
**CLI:** `scenarios_uiflow.c`, a scripted menu session (push, nest, hold, back, device switch); `swaptest uiflow` compares the event-stream hash with an uninterrupted run.
**Unity batch validator** (`Ages.UiFlow.Tests`): prints `AGES-PASS` for binding layout, catalog cook, push/back flow in Play mode, input config applied, `editor.audit`, `editor.windows`, `editor.undo`.

## 8. Dependencies and risks

- **On `main` already:** ABI headers, loader, `ages_core`, `com.twest.ages`, `com.twest.ages.editor`, `gen_bindings.py`, `ages_host_cli`.
- **Not needed:** row 36 `input` (§0.5), any other system.
- **Risks:** UI Toolkit's own focus and navigation events can fire a button as well as our binding (the adapter must own Submit/Cancel for flow screens); paint order and layer order differ if a host draws layers in another order; `generate press` and holds need real device testing.
- **Legal:** derived code only in `epic/` and `EpicDerived/`; no Unreal trademarks in names; no third-party code.
