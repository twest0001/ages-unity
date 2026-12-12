# Dialogue: design (ages_dialog)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **dialog**. Branching conversations between any number of participants: lines, player choices, requirements, side effects, jumps between conversation assets, "go back" and "start over", all saved and hot-swappable.

| Header | Who | What it is |
|---|---|---|
| `native/systems/dialog/include/ages/ages_dialog.h` | public ABI (our code, MIT) | asset blob, commands, choices, function table |
| `native/systems/dialog/src/dialog_internal.hpp` | internal (our code, MIT) | live-state structures and the seam between the ported traversal and the plugin glue; shared by both halves |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, `Engine/Plugins/Experimental/CommonConversation` (96 files fetched into the local UE 5.9.0 source tree).

---

## 0. Decisions at a glance

1. **One small library.** The whole UE runtime is about 5.5k lines, most of it UObject and replication glue. The algorithm is a graph walk of a few hundred lines.
2. **No callbacks into the engine.** UE runs requirements, tasks and side effects as game code in the middle of the walk. Here the library **stops** at any node that needs host code, writes commands, and waits for `complete`. Requirements are evaluated natively against a per-instance **variable block**; game logic reaches them by writing variables (bools, ints, floats). This keeps the ABI one-way and makes every step replayable.
3. **No strings in the library.** Lines, choice texts, speaker names and participants are name ids and indices. The host's asset holds the localised text and maps participant ids to actors.
4. **No participant objects, no networking.** The library is the authoritative conversation state. The host decides who takes part, and replicates the command and choice data itself (the Unity binding shows the shape of that; a netcode adapter is not part of this system).
5. **Node ids, not indices, in live state.** A node has a stable 32-bit id, so editing a dialogue asset while a conversation runs keeps its position.
6. **Everything is MAIN or READ.** Dialogue is not a hot path: no RANGE entry points, no `parallel_for`, no ABI additions.
7. **Deterministic.** Each instance owns a xoshiro128** PRNG seeded by the host; no wall clock; iteration in asset-id and asset order. `AGES_CAP_DETERMINISTIC`.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Native traversal: entry points, lines and choices, requirements, native side effects, branch order, linked sub-conversations with return, auto-advance with a loop guard, commands |
| M2 | State save/load (hot-swap and save games), checkpoints ("back", "repeat", "start over"), asset replacement under live instances, CLI scenario, fuzz |
| M3 | Unity package: `DialogueAsset`, `DialogueRunner`, participants, events, sample UI, inspectors |
| M4 | Graph Toolkit editor, live debugger window |

**Left out, and why**

| UE part | Why |
|---|---|
| `CommonConversationGraph`, `CommonConversationEditor` (~8k lines) | Slate/EdGraph editor code. Ours is a Graph Toolkit editor (§7). Only the compiler's rules are mirrored (§2). |
| Client/server split, RPCs, `NetSerialize`, the script-struct net cache | Unity netcode is the host's. |
| `UConversationRegistry` asset-manager and GameFeatures loading, `FConversationsHandle` streaming | The host loads assets and registers them. Our registry is the set of registered assets. |
| `FConversationMemory` (per-task scratch structs) | Host tasks keep their own state in the host. |
| `FConversationChoiceData`, free-form name/value string parameters, `UserParameters` | Replaced by a `user_data` word and a repeat index (§4.4). |
| Waiting for participants to be "ready to converse" | The host calls `start` when its actors are ready. |
| Blueprint base classes, debug colours, editor-only metadata | Engine side. |

Unity has no first-party dialogue system. Yarn Spinner and Ink are the common third-party choices; this system's point is UE-style graph conversations with requirements, side effects and a live debugger that share AGES conventions with `hsm` and the ability system.

---

## 2. Port map (UE 5.9 → AGES)

**PORT** into `native/systems/dialog/epic/` (EULA only). **OWN** our code. **ENGINE** Unity binding. **SKIP**. Paths relative to `Engine/Plugins/Experimental/CommonConversation/Source/`.

| UE 5.9 source (`CommonConversationRuntime/`) | Lines | Decision | What |
|---|---|---|---|
| `Private/ConversationInstance.cpp`, `Public/ConversationInstance.h` | 847 | **PORT** | Start (entry → legal starting points → random pick), advance (candidates, revalidation, branch order), process node and dispatch on the task result, scope stack, checkpoints, return to last/current/start, next-choice update, default "Continue" choice |
| `Private/ConversationTaskNode.cpp` | 261 | **PORT** | Requirement merge order, side effects after the task unless it aborts, choice generation for destinations, the server-only branch for nodes without choices |
| `Private/ConversationLinkNode.cpp` | 39 | **PORT** | Jump to another entry point with a return scope |
| `Private/ConversationRequirementNode.cpp`, `ConversationChoiceNode.cpp`, `ConversationSideEffectNode.cpp` | 78 | **PORT** | Passed < failed-but-visible < failed-and-hidden |
| `Public/ConversationTypes.h`, `Public/ConversationContext.h` | 793 | **ADAPT** | Task results, choice and branch-point records, in `dialog_internal.hpp` terms (our layout) |
| `Private/ConversationRegistry.cpp` | 614 | **ADAPT** | Only the entry-tag → destinations lookup |
| `Private/ConversationDatabase.cpp`, `Public/ConversationDatabase.h` | 330 | **OWN** | Our asset blob |
| `CommonConversationGraph/Private/ConversationCompiler.cpp` | 448 | **ENGINE** | Rules the C# cook follows: sibling order is left-to-right on the canvas, reroute nodes are removed, only nodes reachable from an entry are cooked. Written from these rules, not translated. |
| `Private/ConversationParticipantComponent.cpp` | 458 | **ENGINE** | Behaviour reference for `DialogueParticipant` (events); written new |
| `Private/ConversationMemory.cpp`, `ConversationContext.cpp`, `ConversationLibrary.cpp` | ~390 | **SKIP** | Blueprint and context plumbing |

### 2.1 Deliberate differences from UE

Each is a fix or a consequence of the ABI. We keep them; tests name them.

| # | UE behaviour | Ours | Why |
|---|---|---|---|
| 1 | "Return to last choice" leaves the target checkpoint on the stack, then pausing pushes it again (duplicates) | The target is popped before it is re-applied, for "last" and "current" alike | Repeated "back" would stick |
| 2 | Restoring a checkpoint appends the branch's return scopes to a stack that already holds them | The saved stack is restored as it was after the branch was applied | Duplicate returns |
| 3 | `ResetConversationProgress` does not clear the scope stack | Start and "start over" clear it | Stale returns |
| 4 | Node chains that never pause recurse without limit | Iterative; after `AGES_DIALOG_MAX_STEPS` nodes the conversation ends with `END_LOOP` | A bad asset must not crash |
| 5 | A line with no destinations and no scope offers no choice at all | One "Continue" choice; taking it ends the conversation | The player must be able to dismiss the last line |
| 6 | Picking an unavailable (failed-but-visible) choice ends the conversation | `AGES_ERR_STATE`, nothing changes | It is a UI mistake, not a story event |
| 7 | A link with an explicit database cannot reach other databases | Links search every registered asset | One rule |
| 8 | Link recursion during choice generation has no limit | Depth `AGES_DIALOG_MAX_LINK_DEPTH`; deeper links are skipped with a warning | A cycle of links must not crash |
| 9 | Client picks are matched by value against current branches | Picks carry a `serial`; a stale serial is refused | Cheap and exact |
| 10 | A destination that yields no choice entry gets a silent branch | Only destinations **without choice defs** do; a repeat count of 0 offers nothing | "Sell which item?" with no items must not be taken by itself |
| 11 | "Return to last choice" with only one checkpoint does nothing, leaving the conversation stuck | Behaves as "return to current choice" | No dead end |
| 12 | An entry or "advance to" that points straight at a link node runs the link as a plain pass-through, skipping the jump | An **entry** that points at a link jumps | The link is how the entry is written |
| 13 | A link node's own requirements are ignored when choices are collected through it | A hidden link is not followed | Same rule as every other node |
| 14 | If every listed choice is unavailable, the player has nothing to pick | "Continue" is appended; it takes a silent destination if there is one, else the conversation ends | No dead end |

Kept as in UE: a choice that was available when offered but fails revalidation ends the conversation; starting points may be failed-but-visible; the branch order that applies is the **current** node's, and it also governs "Continue" among several destinations.

---

## 3. Folders

```
native/systems/dialog/
  include/ages/ages_dialog.h      public ABI (MIT)
  epic/dialog_flow.cpp            ported traversal (EULA only)
  src/dialog_internal.hpp         shared structures (MIT, ours)
  src/dialog_plugin.cpp           descriptor, table, handles, asset registry (A)
  src/dialog_asset.cpp            blob validation (A)
  src/dialog_state.cpp            state save/load (C)
  tests/                          asset_builder.hpp, test_flow.cpp (A), test_state.cpp (C)
  CMakeLists.txt                  (A)
native/hosts/cli/scenarios_dialog.c   (C)
Packages/com.twest.ages.dialog/       (D)
```

---

## 4. Data model

### 4.1 Asset

One blob per dialogue asset (header comment in `ages_dialog.h`): header, nodes sorted by id, links, requirements, effects, choices, variables, entry points. Validated completely on registration.

| Node kind | Behaviour when entered | UE counterpart |
|---|---|---|
| `LINE` | pause: show the line, offer choices | task returning "pause and send choices" |
| `ACTION` | emit `EXEC`; the host decides the result | any custom task |
| `PASS` | advance | base task |
| `LINK` | jump to an entry point, come back when it dead-ends | link node |
| `RETURN_LAST`, `RETURN_CURRENT`, `RETURN_START` | go back to a checkpoint or the start | the three return results |
| `END` | end the conversation | abort result |

Entry points are table rows, not nodes: `(entry_id, identifier_id) → destination nodes`.

### 4.2 Variables and requirements

An asset declares variables (name id, `I32` or `F32`, default). Each instance has its own copy, taken from its start asset; the host writes them. A requirement is `var op constant` plus the result when it fails (`FAILED_VISIBLE` or `HIDDEN`). A node's result is the worst of its requirements. Host-only conditions ("has the player visited the mill?") are variables the host keeps current, then `refresh`.

A variable index in a requirement or effect always means the **start asset's** table. Assets reached by a link must declare the same names; the library resolves each reference by name id into the instance's block, and a name the start asset lacks reads as 0 and ignores writes (logged once).

### 4.3 Side effects

`SET` and `ADD` on a variable are applied by the library. A `HOST` effect becomes an `EFFECT` command. A node with a `HOST` effect, like an `ACTION` node, waits for `complete` before choices are computed, so requirements see what the effect changed. Effects of a node run after its task and not at all when the task aborts.

### 4.4 Choices

A node's **choice defs** are the buttons that lead *to* it (UE: choice sub-nodes on the destination). A destination without choice defs is followed silently. A choice def with `repeat_var` produces one entry per index `0 .. vars[repeat_var]-1` ("sell which item?"); the index comes back to the host as `param` on the node's commands. This replaces UE's dynamic-choice virtual.

---

## 5. Life of a conversation

```
create ──start──▶ enter node ─┬─ LINE ───────────────▶ WAITING_CHOICE ──choose──▶ enter node
                              ├─ needs host ─────────▶ WAITING_HOST ──complete──▶ (result)
                              ├─ PASS / LINK ────────▶ enter node
                              └─ END / no destination ▶ ENDED
```

Each call runs the walk until it must wait or ends, and writes commands: `NODE_ENTER` for every node, `EXEC` and `EFFECT` when the host has work, `LINE`, `CHOICES`, `ENDED`. The caller passes the command buffer (`AGES_DIALOG_MAX_CMDS` entries is always enough), so nothing is queued inside the library. `choose` and `complete` carry the instance's `serial`, which changes every time it starts waiting.

The host handles the commands in order and may call the library again only after reading them all (a host task that completes at once calls `complete` after the loop).

---

## 6. C ABI

`ages_dialog_api` (API 1.0): `asset_register/unregister`, `instance_create/destroy`, `vars_write/read`, `start`, `choose`, `complete`, `refresh`, `abort`, `instance_info`, `choices_read`, `instance_list`. Documented in the header. MAIN except `vars_read`, `instance_info`, `choices_read`, `instance_list` (READ).

**State** (`desc.state_schema` 1): chunk `DLGI` (v1): instance slots with generations, status, serial, PRNG, variables, current node, branch list, scope stack, checkpoints. Assets are not saved; the host re-registers them before `state_load`. After a load, a node id missing from its asset ends that instance with `END_ASSET` on its next call. Loads are strict: every count and index is checked, and a failed load leaves the context empty.

**Asset replacement** (same id, new bytes): live instances keep their node ids and variables (by name). A missing current node ends the instance with `END_ASSET` on its next call.

**Limits** are in the header and answered by `query` (`max_instances`, `max_choices`, `max_cmds`, `max_scope_depth`, `max_checkpoints`).

---

## 7. Unity binding (`com.twest.ages.dialog`, C# `Ages.Dialog`)

Generated bindings (`scripts/gen_bindings.py` needs no new table row). Package layout as `com.twest.ages.hsm`.

**Runtime**

| Type | Role |
|---|---|
| `DialogueAsset : ScriptableObject` | nodes, links, variables, entries, `LocalizedString`-ready text per line and choice (plain strings in M3); cooks to the blob (`ISerializationCallbackReceiver`-free: cooked on save/import) |
| `DialogueWorld` (static, `SystemHandle<ages_dialog_api>`) | asset registration, command buffer, hot-swap re-registration |
| `DialogueRunner : MonoBehaviour` | one conversation: `StartDialogue(entry)`, `Choose(i)`, `SetVariable`, events `LineShown`, `ChoicesChanged`, `Ended` |
| `DialogueParticipant : MonoBehaviour` | participant id → this object; display name; per-participant events |
| `DialogueTask : ScriptableObject` (abstract) | host code for `ACTION` nodes and `HOST` effects; finishes through a `DialogueTaskContext`, now or later |
| `DialogueSampleView` | a small UI Toolkit line-and-buttons panel, in `Samples~` |

**Editor** (docs/EDITOR-UX.md)

- Inspector for every authoring type (`AgesInspector`), with cook status and an issue list with fixes (missing entry, unreachable node, link to an unknown entry, undeclared variable). Until the graph editor exists, the `DialogueAsset` inspector is the authoring tool: a searchable node list, the selected node's fields and link menus.
- **Graph editor** (M4): Graph Toolkit `.agesdialog` graph. A node is a line or action; its requirements, choices and effects are blocks on it, matching UE's sub-node layout; entry nodes and link nodes by name; sibling order from canvas x. Importer makes the `DialogueAsset` the main object.
- **Dialogue Debugger** window (`Window/AGES/Dialogue/Dialogue Debugger`): live instances, current node, choices with availability, variables (editable in Play mode), the command log, hot-swap chip.
- Menus: `Assets/Create/AGES/Dialogue/…`, `GameObject/AGES/Dialogue/Runner`, `Component/AGES/Dialogue/…`; icons from `scripts/gen_editor_icons.py`.
- `package.json` and README carry the fork notice and EULA (ARCHITECTURE §1a).

---

## 8. Dependencies

On `main` already: `native/core` (handle pool, blob reader/writer, PRNG, host), the loader, `ages_host_cli`, `com.twest.ages`, `com.twest.ages.editor`, `gen_bindings.py`, `build.sh`, `check_unloadable.sh`. No other system library is needed. SCOPE-ALL lists `hsm` as a dependency; in practice the two only meet in the host (a state-machine task that starts a dialogue and succeeds when it ends), which a sample can show later without a package dependency.

---

## 9. Tests

| ctest and section | Covers |
|---|---|
| `ages_dialog_test_flow`: linear, requirements, guards | silent destinations, default "Continue", hidden and visible-but-unavailable, refresh, loop guard, unknown entry |
| `ages_dialog_test_flow`: link and return, link cycle, links across assets | link and return, cycle cut at depth, a link into another asset, hidden link, nested links |
| `ages_dialog_test_flow`: effects, returns, return current and start, repeat choices, branch orders, bad assets | native set/add, host effect waits, abort skips effects, all three returns, repeat choices, first/last/random, the validation rules, ADVANCE_TO and PAUSE results |
| `ages_dialog_test_state` | save/load round-trips (waiting for a choice and for the host) and continues identically; asset edit keeps position; missing node ends; 4k mutated state blobs |
| `ages_dialog_test_fuzz` | 10k byte-mutated asset blobs, each refused or driven without crash or leak |

`ages_host_cli` scenario `dialog` (C): scripted conversations over many instances with a host task and effects, observation hash; `swaptest dialog v1 v1 --frames 2000 --every 50` must match an uninterrupted run.

**Unity validator** (D): `Ages.Dialog.EditorTools.DialogueValidation.Run`, logging `AGES-PASS`/`AGES-FAIL`: binding struct sizes match the header's asserts, a sample asset cooks and registers, a scripted conversation reaches its expected lines, hot-swap mid-conversation keeps the position, the editor audit and window checks pass.

---

## 10. Licence, names, sources

- `native/systems/dialog/epic/` holds only derived code, each file with the §1a header and Epic's two notice lines. The public header and everything else is ours (MIT). The package ships the EULA.
- No `.tps` files in the plugin; no third-party code.
- Names: system `dialog`, user-facing "Dialogue". "Common Conversation" (Epic's plugin name) is not used in any identifier or UI.
- `docs/SOURCES.md` gets a section listing the files of §2.

## 11. Risks and open points

| Risk | Note |
|---|---|
| Requirements are variables, not code | A game with many world-state conditions must push them into variables before `start`/`choose`/`refresh`. The binding gets an `IDialogueVariableSource` hook that refreshes them just before each call. |
| Scripted-dialogue users expect a text format | Not in scope; the cooked blob and the C# builder allow an importer later. |
| Participant "busy" rules (one actor in two conversations) | Host side, in `DialogueParticipant`. |
| Nothing built yet | First step for any track: compile the header check (A's step 1). |
