# `gplay`: world conditions, targeting, interactions and binding batches

Source: Unreal Engine 5.9.0 (tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`).

Status: built and tested natively and in Unity. See [`docs/STATUS.md`](../../STATUS.md).

## 1. Contracts

| File | Owner and licence | Content |
|---|---|---|
| `native/systems/gplay/include/ages/ages_gplay.h` | ours, MIT | the whole C API: one function table, `AGES_GPLAY_API` 1.0, state schema 1 |
| `native/systems/gplay/epic/include/ages/epic/ages_gplay_defs.h` | ours, EULA (derived) | cooked asset layouts: AGCQ, AGTP, AGIA, AGOD, AGBB |
| `native/tests/headers/check_gplay_headers.sh` | ours, MIT | compile check of both |

The headers are the specification of names, layouts and call rules. This file says what is behind them.

**One library, `ages_gplay`, four modules:** `cond`, `target`, `interact` (with behaviors) and `bind`. It links the shared tag code (`ages_epic`, interface `native/systems/tags/include/ages/tags_iface.hpp`). It calls no other system: anything that needs the engine, `sobj` or `hsm` leaves as a job or a command, and the host feeds the answer back.

**Layout and include direction.** Ported code goes in `native/systems/gplay/epic/src/`, our own code (plugin, handle tables, worlds, state chunks, command queue) in `src/`. Own headers never include the derived header (`scripts/check_unloadable.sh` enforces it), so asset parsing and validation live in `epic/src` behind own interface headers `src/iface_<module>.hpp`. `src/` and `tests/` of this system may include it.

**ABI rules** are those of `docs/ARCHITECTURE.md` §2 to §4: handles are index and generation, saved in state; every blob is untrusted; no threads, no libstdc++; memory through the host. No `host->parallel_for` is used, so `AGES_CAP_HOST_PARALLEL` stays off. Capabilities: `STATE_SAVE`, `BATCH_JOBS`, `DETERMINISTIC`.

**Determinism:** iteration in slot or creation order, no hash-order iteration, `ages_core` maths. The two places that remove by swap (the filter pass and the behavior registry) do so because the original's order depends on it.

## 2. `cond`: world conditions (PORT the evaluator)

Source: `Runtime/WorldConditions` (`WorldConditionQuery.cpp`, `WorldConditionContext.cpp`, `WorldConditionTypes.h`, `WorldConditionSchema.cpp`); tag query conditions in `.../SmartObjects/.../WorldConditions/`; slot conditions in `GameplayInteractionConditions.cpp`.

- **Evaluation, exactly as `FWorldConditionContext::IsTrue`:** not initialised or not activated gives false; an empty query gives true; a cached query result is returned as is. Otherwise: a result and operator stack of `MaxExpressionDepth + 1` (5) entries; per item, store the item's operator at the current depth, deepen to `next_expression_depth`, take the cached or fresh result (inverted when asked), push it one level down, then fold with `MergeResults` while the depth exceeds `next_expression_depth`. A condition result is cached only when the condition allows it, and the query result only when every condition evaluated allowed it.
- **Initialisation transform** (`FWorldConditionQueryDefinition::Initialize`): the first operator becomes COPY, authored depth is clamped to 3, and each item takes the next item's depth (0 for the last).
- **Adapted data:** a schema of up to 32 typed slots, DYNAMIC (passed on every eval) or PERSISTENT (written once with `cond_write`, kept in the state). Condition kinds are a closed set (`AGES_GPLAY_COND_*`); HOST reads a BOOL slot and replaces custom condition classes.
- **Invalidation:** `cond_write` clears the cached result of every condition that reads the slot, and the query result. This is the port of delegate invalidation. A result that depends on a DYNAMIC slot is never cached.
- **Activation** fails (`AGES_ERR_STATE`) if a persistent slot a condition reads was never written. A tag query that fails to evaluate is false.
- `cond_describe` ports `GetDescription` ("IF [..] AND (..)", NOT); `cond_validate` ports `GetValidationIssues`, plus our blob checks.
- `cond_eval_range` mutates cached results in the states it is given, so a state may appear only once across concurrent calls.

## 3. `target`: targeting (PORT the pipeline)

Source: `Experimental/GameplayTargetingSystem` (`TargetingSubsystem.cpp` and `Tasks/`).

- Tasks run in preset order. Selection appends, deduplicated by entity. A filter pass iterates **in reverse with remove-at-swap**; keep that order. A sort adds `raw / max * (ascending ? 1 : -1)` to each score (`SafeDivide` gives 0 when max is 0), then sorts by score; the sort is always stable here (the original's unstable sort leaves ties unspecified).
- The async task state becomes **rounds**. `target_step_range` advances each request until it needs the host, writing at most one job per request; `target_resolve` takes the reply; the host repeats until nothing is pending. `IMMEDIATE` is a flag the host honours by looping in the same frame. Wall-clock time slicing becomes the host's choice of range per frame.
- Replies for a stale `task_index` are dropped. Hits on ignored entities (source and instigator when flagged, and the request's list) are removed by the library, whatever the host's physics did.
- **Class filter** (`IsA`) becomes a tag hierarchy match of the hit's tags against the required and ignored lists.
- `FScalableFloat` values are baked to constants at cook time. At most `AGES_GPLAY_MAX_TARGETS` targets; extra selections are dropped and logged once per request.
- **Axes** come from `ages_space`, and are used only here: the cylinder check is the distance in the plane normal to `up` (the original uses `DistSquared2D`); the capsule axis is `up`, emitted in the job; offsets and box half extents are authored as (forward, right, up); a swept shape's frame is `make_frame(direction, up)` times the authored yaw, pitch, roll.
- The original's default literals (swept radius and trace length of 10 cm) are authoring defaults in the binding, scaled by `meters_per_unit`. The library has no defaults.

## 4. `interact`: interactions and behaviors (PORT the rules)

Source: `Runtime/GameplayInteractions` (the context, the `StateTree/GameplayInteraction*Task.cpp` tasks, `AITask_UseGameplayInteraction.cpp`), `Experimental/GameplayBehaviors` (`GameplayBehaviorSubsystem.cpp`, `GameplayBehavior.cpp`), `Runtime/GameplayBehaviorSmartObjects` (`AITask_UseGameplayBehaviorSmartObject.cpp`).

Everything here is MAIN: a command processor.

**Session flow.** The host claims the slot with `sobj`, then `session_begin`. Commands: optional MOVE_TO → (MOVE_SUCCEEDED) SOBJ_USE → BEHAVIOR_TRIGGER or HSM_START → … → SOBJ_RELEASE → SESSION_ENDED with a result and an abort reason (EXTERNAL for ABORT, INTERNAL for INVALIDATED). An internal abort does not release a claim that no longer exists. Any end stops the running behavior or state machine and exits the active tasks first.

**Keep this quirk:** a behavior that ends during its own trigger makes the session **fail**. The host reports it as BEHAVIOR_ENDED before BEHAVIOR_STARTED.

**Interaction tasks** are state machine tasks of host-registered kinds. The host forwards their TASK_ENTER and TASK_EXIT with `tasks_post`; the `AGIA` asset maps `task_kind` to a type and its parameters. The library applies the policy (`AGES_GPLAY_MODIFY_*`, `AGES_GPLAY_TRIGGER_*`, "external stop is failure") and emits commands: slot tag add or remove, slot event, slot enable, state machine event, parameter, task result. An abort counts as Stopped, which the library handles itself.

**Slot mirror.** The library keeps runtime tags and the enabled flag of the session object's slots: a snapshot at `session_begin`, then `slots_post`. It also applies its own tag and enable commands to the mirror as it emits them, so an undo does not depend on the host posting them back first. Undo needs it ("was the tag removed by us", "was the slot enabled before"). Sync tasks watch it. `slots_post` must receive the changes the host itself made from gplay's commands; applying one twice is harmless.

**FindSlot** uses the `AGOD` asset (slot activity tags and link annotations, cooked from the same authored data as the `sobj` template) and writes the slot index to a state machine parameter (HSM_PARAM). Other tasks name it through `target_find_kind`.

Stopping a session's behavior with `behavior_stop` emits BEHAVIOR_END with the session and the definition id; the host then reports BEHAVIOR_ENDED as usual.

**Behaviors.** A per-agent registry: `behavior_begin`, `behavior_end`, `behavior_stop` (reverse order, interrupted), `behaviors_list`. Session behaviors enter it on BEHAVIOR_STARTED. No SESSION_ENDED is emitted while a trigger is still being processed.

**Not ported (engine side):** entrance location, montage and contextual animation tasks. The interaction slot conditions are expressed as `cond` TAG_MATCH conditions over a slot the host fills with activity or runtime tags.

**Documented deviation:** effects arrive one frame later than the original's synchronous delegates. Timing differs, order does not.

## 5. `bind`: property binding batches (PORT the copy rules)

Source: `Runtime/PropertyBindingUtils` (`PropertyBindingBindingCollection.cpp` `PerformCopy`, `PropertyBindingPath.cpp` and `PropertyBindingTypes` for compatibility and copy types); tests in `PropertyBindingUtilsTestSuite`.

- Flat typed memory blocks replace UObject property paths. A cooked batch lists `{source block, offset, destination block, offset, copy type}`.
- `bind_compat` is the promotion matrix; `bind_copy_range` runs a batch over instances. A copy outside a block is skipped, as the original skips an unresolved path. Offsets may be unaligned: use `memcpy`. Instances in one call must not share destination memory with another concurrent range.
- **Deviation:** float or double to integer saturates and NaN gives 0 (undefined in the original).
- Path resolution and reflection are not ported; the binding resolves offsets at cook time.

## 6. State and hot-swap

Chunks: `GWLD` (worlds and the undrained command queue), `GCND` (condition states: persistent values and cached results), `GTRQ` (requests with their targets), `GISN` (sessions, slot mirrors, behaviors). `bind` has no state. Assets and the tag dictionary are host-owned and re-registered before `state_load`, which refuses (`AGES_ERR_STATE`) a state that names a missing asset. A request that is WAITING_HOST stays so across a swap; the host drops its in-flight jobs and calls `target_step_range` again, so `state_load` turns WAITING_HOST back into PENDING and the step re-emits the job.

## 7. Unity package `com.twest.ages.gplay` (namespace `Ages.Gameplay`)

Skeleton: `package.json`, `Runtime/Ages.Gameplay.asmdef`, LICENSE. To build: `AgesGameplayWorld` (drives the jobs and commands), `AgesTargetable`, targeting preset assets with `[SerializeReference]` tasks, the physics jobs as `OverlapSphereCommand`/`OverlapBoxCommand`/`OverlapCapsuleCommand`/`RaycastCommand`/`SpherecastCommand`/`BoxcastCommand`/`CapsulecastCommand` batches, a condition editor with the live description, targeting and interaction debuggers, an `AgesGameplayBehavior` ScriptableObject, and a sample scene. Interactions use `com.twest.ages.smartobjects` and `com.twest.ages.hsm`.

## 8. Changes needed in other systems (not applied)

1. **`hsm` 2.1:** `ages_hsm_cmd._pad0` becomes `exit_status` on STATE_EXIT and TASK_EXIT: 0 running or interrupted, 1 succeeded, 2 failed. Same values as `AGES_GPLAY_EXIT_*`. Older libraries write 0. Without it, OnExitStateFailed and OnExitStateSucceeded never fire.
2. **`sobj` 1.1 (appended):** `slot_tags_modify` (per-op changed flag), `slot_tags_get` (READ), `slot_set_enabled` (returns the previous value), `slot_event_send(tag, payload)`, and event kinds TAG_ADDED, TAG_REMOVED, SLOT_EVENT, SLOT_ENABLED, SLOT_DISABLED through a new `events_drain_ex` with a larger event struct; the old `events_drain` skips the new kinds. Until then the host or test mirrors slot tags itself.

`scripts/gen_bindings.py` already has the `gplay` → `Ages.Gameplay` entry.

## 9. Acceptance

Each line is a ctest or script step printing `AGES-PASS GP-<area>-<n>` or `AGES-FAIL`. The test sources list them. Golden tests ported from the original go in `native/systems/gplay/epic/tests/` (excluded from the library by the CMake file) and cite the original test name.

## 10. Risks

- `hsm` 2.1 and `sobj` 1.1 are needed for the full interaction behavior.
- One host round trip per targeting task per frame: a host that does not loop for IMMEDIATE requests adds latency.
