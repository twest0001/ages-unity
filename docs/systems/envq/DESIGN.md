# Environment queries + perception: design (`ages_envq`)

**System:** `envq`.
**Source:** Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, module `Engine/Source/Runtime/AIModule` (EnvironmentQuery, Perception, team interface). About 20k lines read; about 9k of them get ported.

**Contract files (ours, compile-checked, parsed by `scripts/gen_bindings.py`):**
- `native/systems/envq/include/ages/ages_envq.h`: our own header (MIT). Handles, entities, runs, the host-query protocol, perception input and output, and the 32-function table.
- `native/systems/envq/epic/include/ages/epic/ages_envq_defs.h`: derived header (EULA only). Every 5.9 enum value, the template model (options, generators, tests) and the sense configurations.
- `native/systems/envq/src/seam.hpp`: internal C++ interface between the queries side and the perception side.
- `native/tests/headers/check_envq_headers.sh`: gcc, clang and MinGW; C11 and C++17; `-Wpadded -Werror`. It prints `AGES-PASS envq headers`.


## 0. Decisions at a glance

| # | Decision |
|---|---|
| D1 | **One library, `ages_envq`**, for queries and perception. They share the entity table, team attitudes and host-query batching, and the perceived-entities generator reads perception memory directly. Package `com.twest.ages.envq`, C# namespace `Ages.Envq` (gen_bindings default; see §14 Q1). |
| D2 | **Port as-is behind the C ABI.** Instance engine, scoring, normalization, sort, random-best pick, generator and test maths, stimulus memory, aging, every sense: ported into `epic/`. **Adapt** what touches the world: traces, overlaps, navigation and volumes become **host requests**. **Own:** glue, entity table, request plumbing, state blob. **Skip:** UObject and Blueprint glue, debug rendering, gameplay debugger. |
| D3 | **Host requests in rounds (the top risk).** A RANGE step over query slots consumes the previous round's results and writes new requests. The host executes each round as batches (Unity `RaycastCommand`, `SpherecastCommand`, `BoxcastCommand`, `CapsulecastCommand`, `Overlap*Command`; NavMesh on the main thread). One test pass over N items becomes one batch of N requests, not N synchronous calls. |
| D4 | **Deterministic slicing.** 5.9 caps query work at 10 ms of wall clock per tick and runs sight traces asynchronously. We cap item evaluations per slot per frame (`item_budget`) and queries per frame (`max_queries_per_frame`); sight results apply in the same update. The same inputs give the same results on every machine and at every frame rate the host steps at. |
| D5 | **Contexts are values.** 5.9 context classes (Blueprint or C++) become host code: the run request carries every host context's values (location, rotation, entity). `QUERIER` and `ITEM` are built in. Values are read once at `query_run`; 5.9 reads them lazily at first use, which only matters if a context changes while the query runs. |
| D6 | **Templates are descs**, registered per context with host ids like `sobj` definitions. They are not in the state blob: the host registers them again before `state_load`. Named query parameters are `{name id, float}`; a missing one reads as 0, as in 5.9. |
| D7 | **No ABI addition.** Host API v2 already has `parallel_for`, `AGES_HOST_FLAG_FRAME_PARALLEL` and `AGES_CAP_HOST_PARALLEL`. The design runs its parallel work in RANGE calls, so it doesn't need them; milestone 4 may add an optional sight pre-pass on `parallel_for` (§6). |
| D8 | **Axis- and unit-neutral.** Every horizontal plane, height offset, heading, ring angle and projection goes through `ages_space`. Every centimetre constant goes through `meters_per_unit`. Angles in the descs are radians (the binding converts authored degrees). Grep gate plus space-invariance test (§8). |
| D9 | **No physics world of our own.** Queries ask the host's physics (PhysX in Unity) and navigation. `phys` (row 2) can serve requests later through the same protocol. |

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Plugin glue, worlds, entities, templates; run modes; simple grid + distance + dot + trace; the round protocol against the CLI toy world |
| M2 | All generators (donut, circle, cone, current location, pathing grid, entities, perceived, composite, context items) and projections; all tests; debug data; hot-swap mid-query |
| M3 | Perception: listeners, memory, aging, forgetting, dominant sense; sight (priority, cone, lose-sight radius, auto-success, host visibility); hearing (range, loudness, delay); touch, damage, team, prediction, host sense; hot-swap mid-sight |
| M4 | Unity package, editor tools, sample scene; optional sight pre-pass on `parallel_for` |

Out of scope: navigation itself (Recast, path following: host or a later system), behaviour trees (separate row), crowd avoidance, Mass-based queries, PawnSensing.

## 2. Port map (UE 5.9 → AGES)

Legend: **PORT** = derived code in `epic/`, same maths; **ADAPT** = derived code with the world access replaced by host requests or entity-table reads; **OWN** = our code in `src/`, written from the behaviour, not from Epic code; **ENGINE** = stays in the host; **SKIP** = not needed.

All paths are under `Engine/Source/Runtime/AIModule/`.

### 2.1 Queries (`native/systems/envq/epic/query/`)

| UE 5.9 | Lines | Verdict | Notes |
|---|---|---|---|
| `Classes/EnvironmentQuery/EnvQueryTypes.h`, `Private/EnvironmentQuery/EnvQueryTypes.cpp` | 1.7k | PORT | `FEnvQueryResult`, item details, `FEnvQueryInstance` data, item iterator (`SetScore`, `SetScoreInternal`, `CheckItemPassed`, `ForceItemState`, `SkippedItemValue`), `FEnvTraceData`, `FEnvDirection`. The enums are in `ages_envq_defs.h` already. |
| `Private/EnvironmentQuery/EnvQueryInstance.cpp` | 1.0k | PORT | `ExecuteOneStep` (generator step, test loop, the single-result final-condition rule, option fallthrough when nothing passes), `StoreTestResult`, `NormalizeScores`, `SortScores`, `PickSingleItem`, `PickRandomItemOfScoreAtLeast` (95%, 75%), `FinalizeQuery`, `FinalizeGeneration`, item reservation. Wall-clock checks → item budget (D4). |
| `Private/EnvironmentQuery/EnvQueryManager.cpp` | 1.5k | ADAPT | `CreateQueryInstance` (test auto-sort: filters first, then by cost, stable; in single-result mode the most expensive filter moves last), the run loop (breadth-first across queries) → `query_frame_begin` slots. Skip the UObject cache, debugger, Mass and Blueprint wrappers. |
| `Private/EnvironmentQuery/EnvQueryTest.cpp`, `Classes/EnvironmentQuery/EnvQueryTest.h` | 0.7k | PORT | `NormalizeItemScores` (base, clamping, reference value, value span, equations, scoring factor), filter defaults, cost. |
| `Private/EnvironmentQuery/EnvQueryGenerator.cpp`, `EnvQueryGenerator_ProjectedPoints.cpp` | 0.3k | ADAPT | Projection → `REQ_NAV_PROJECT` (navigation) or `REQ_TRACE_HIT` from up to down (geometry), stable discard of misses, post-projection offset. |
| `Private/EnvironmentQuery/Generators/*` (SimpleGrid, Donut, OnCircle, Cone, CurrentLocation, PathingGrid, ActorsOfClass, PerceivedActors, Composite) | 1.8k | PORT / ADAPT | Maths verbatim with axes through `Space` (§8). OnCircle's navigation trace → `REQ_NAV_RAYCAST`, ledges → `REQ_NAV_LEDGES`, geometry → `REQ_TRACE_HIT`. PathingGrid's navigation flood → `REQ_PATH` with `max_distance` = range × scan multiplier per point (§5.3). ActorsOfClass → entity table with `category`. PerceivedActors → `perception_perceived` (seam). |
| `Private/EnvironmentQuery/Tests/*` (Distance, Dot, Trace, Overlap, Project, Pathfinding, PathfindingBatch, Volume, GameplayTags) | 1.7k | PORT / ADAPT | Value maths verbatim; each world access becomes one request per (item, context value) pair. Trace: offsets along up, ignores the context's and the item's entities, box rotated to face along the trace. Pathfinding: skip-unreachable forces Failed. Tags: `native/epic/tags` query evaluation, ancestors from the world's tag table (`tags_define`, core `TagTable`). |
| `Private/EnvironmentQuery/EnvQueryTraceHelpers.cpp` | 0.5k | ADAPT | Batch projection and trace semantics (vertical offsets, extents, which hit counts) are spelled out as request fields and result rules (§5.3). |
| `Private/EnvironmentQuery/Items/*`, `Contexts/*` | 0.6k | PORT (point, oriented point, actor) / OWN (contexts) | Item types collapse into one record (§4.4). Querier and item contexts built in; the rest are host values (D5). |
| `EnvQueryOption`, `EnvQuery`, `EnvQueryNode` | 0.3k | ADAPT | The template model in `ages_envq_defs.h`. |
| `Tests/EnvQueryTest_Random`, `Items/EnvQueryItemType_Direction`, `Generators/EnvQueryGenerator_BlueprintBase`, `EnvQueryInstanceBlueprintWrapper`, `EQSRenderingComponent`, `EQSTestingPawn`, `EnvQueryDebugHelpers`, `EnvQueryContext_BlueprintBase` | — | SKIP | Random is deprecated. Blueprint generators → `GEN_CONTEXT_ITEMS`; Blueprint contexts → host context values. The debug views are Unity editor tools (§9.4) fed by `query_debug_*`. |

### 2.2 Perception (`native/systems/envq/epic/perception/`)

| UE 5.9 | Lines | Verdict | Notes |
|---|---|---|---|
| `Classes/Perception/AIPerceptionTypes.h`, `Private/Perception/AIPerceptionTypes.cpp` | 0.6k | PORT | `FAIStimulus` (age, expiration age, strength, locations, tag, flags, `NeverHappenedAge`), `FAISenseAffiliationFilter`. |
| `Private/Perception/AIPerceptionSystem.cpp` | 0.7k | ADAPT | Update order: aging every `PerceptionAgingRate`, senses' time, listener locations, delayed stimuli sorted by time, stimulus processing. Listener and source registration → entity table and listener pool. |
| `Private/Perception/AIPerceptionComponent.cpp` | 0.9k | PORT | Per-listener memory (`FActorPerceptionInfo`): `ProcessStimuli`, `ConditionallyStoreSuccessfulStimulus` (younger or stronger), failure marks no-longer-sensed, `RegisterStimulus` sets expiration from the sense's max age, `AgeStimuli`, forgetting (`bForgetStaleActors`), dominant sense, hostile/friendly flags. Delegates → perception events. |
| `Private/Perception/AISense_Sight.cpp` | 1.1k | ADAPT | Digested configs, query importance and score (age in updates + importance), in-range sorted and out-of-range round-robin lists, `ComputeVisibility` (auto-success from last seen location, lose-sight radius when last visible, cone with backward offset and near clip, host visibility), status update and stimulus rules, query add/remove/move. Sync and async traces → `ages_envq_los_request` batch, applied in `perception_update_end` (D4). |
| `Private/Perception/AISense_Hearing.cpp`, `AISense_Touch.cpp`, `AISense_Damage.cpp`, `AISense_Team.cpp`, `AISense_Prediction.cpp`, `AISense_Blueprint.cpp` (event part) | 0.8k | PORT | Hearing: range² × loudness², max range × loudness, affiliation, delay = distance / speed of sound. Team: same team and within range. Prediction: location + velocity × time. Host sense = the Blueprint sense's event path. |
| `Classes/Perception/AISenseConfig*.h`, `Private/Perception/AISense.cpp` (config constructors) | 0.6k | PORT | `ages_envq_sense_config` (§4.6). Sight defaults are not in code (5.9 reads them from config files); ours are in §4.6. |
| `Classes/GenericTeamAgentInterface.h`, `Private/AIInterfaces.cpp` | 0.2k | PORT | `FGenericTeamId` (255 = no team), default attitude solver (same team friendly, otherwise hostile), override table. |
| `AIPerceptionStimuliSourceComponent`, `AIPerceptionListenerInterface`, `AISightTargetInterface` | 0.3k | ADAPT | Entity flags `SIGHT_TARGET` and `HOST_VISIBILITY`; listeners are handles. |
| `PawnSensingComponent`, line-of-sight hearing fields, `AISense_Blueprint` UObject parts, gameplay-debugger categories | — | SKIP | Legacy, unused in 5.9, or Unity editor tools. |

### 2.3 Own code (`native/systems/envq/src/`)

Plugin table and `ages_plugin_get`, handle pools, world and entity table with a spatial hash (`cell_size`), template validation and copy, run-request copy, slot selection, request writing and result reading, state save and load, `Space` helpers (`src/space.hpp`), RNG streams (core `ages::Rng`).

## 3. Libraries and folders

```
native/systems/envq/
  CMakeLists.txt                     A: ages_add_system(envq SOURCES <every src/*.cpp> TESTS ...)
  include/ages/ages_envq.h           ours (contract)
  epic/include/ages/epic/ages_envq_defs.h   ours (contract, derived)
  src/seam.hpp                       ours (A/B interface)
  src/plugin.cpp                     A  table, ages_plugin_get, validation, forwarding to B
  src/world.hpp/.cpp                 A  World, entity table, spatial hash, attitudes
  src/templates.hpp/.cpp             A  validation, copy, template_info
  src/query.hpp/.cpp                 A  instances, run, frame begin/end, results, debug
  src/requests.hpp/.cpp              A  request writers and result readers
  src/state.cpp                      A  state_save / state_load (EWLD EENT ETPL EQRY EQEV + calls into B)
  src/space.hpp                      A  Space: up/forward/right, horizontal(), vertical(), heading(), units.cm()
  src/perception.hpp/.cpp            B  Perception, listener pool, update begin/end, events
  src/perception_state.cpp           B  ELIS ESGT EDLY EPEV chunks
  epic/query/*.hpp|.cpp              A  instance engine, iterator, normalization, generators, tests
  epic/perception/*.hpp|.cpp         B  stimulus, listener memory, senses
  tests/test_envq_*.cpp              A, B (own names: test_envq_query_*, test_envq_perception_*)
native/hosts/cli/scenarios_envq.c    C  toy collision + navigation world, scripted scenarios
native/tests/headers/check_envq_headers.sh, envq_headers_check.c   ours
Packages/com.twest.ages.envq/        D
Assets/AgesSamples/EnvQuery/         D
```

`ages_add_system` globs `epic/**.cpp`. A's `CMakeLists.txt` lists sources with `file(GLOB ... CONFIGURE_DEPENDS src/*.cpp)`, so B adds files without touching it. The library links `ages_core` and `ages_epic` (for `native/epic/tags`).

## 4. Data model

### 4.1 Worlds and entities

A **world** (`world_create`) owns an entity table, team attitude overrides, query instances, listeners and its perception state. Several worlds may exist (`AGES_ENVQ_MAX_WORLDS`); nothing is shared between them except the context's templates. Each world has its own tag hierarchy (`tags_define`, core `ages::TagTable`, as in `sobj`).

An **entity** (`ages_envq_entity_desc`) is a host id with a pose, velocity, team, flags, sight offset, category and up to 7 tags. Queries use entities as items (entities generator), as the querier (pose read live each step), as trace-ignore targets, and in tag tests. Perception uses them as listener bodies and stimulus sources. `entities_set_motion` updates poses each frame. Entities sit in a uniform spatial hash (`cell_size`) for the entities generator's radius search and sight candidate lists. Iteration order is always ascending id (seam).

### 4.2 Templates

`ages_envq_template_desc` holds `options[]`, `generators[]` and `tests[]` in flat arrays. An option names one generator and a run of tests. A composite generator names a run of child generators (`first_child`, `child_count`). `template_register` validates everything: kinds, counts within limits, child ranges acyclic, tag query blobs parse, item types compatible with tests. It copies the template into context memory, sorts each option's tests as 5.9's `CreateQueryInstance` does, and precomputes the request kinds and host contexts it uses (`template_info`). A test sees items of its generator's type; 5.9's `ItemType` compatibility checks become validation errors (`AGES_ERR_INVALID_ARG`).

Numbers that a designer may bind to a query parameter are `ages_envq_value {value, param}`. At run time a nonzero `param` reads the run's parameter of that name id; a missing one reads 0. Ints are the value truncated toward zero, bools are `value > 0`. 5.9 bit-encodes ints in floats; we don't, because hosts pass parameters by name, not by property.

### 4.3 Runs, contexts and parameters

`query_run` copies the run desc, contexts and parameters into the instance and resolves the querier: the entity's live pose if `querier` is registered, otherwise `querier_pos`/`querier_rot`. Context ids: `CTX_QUERIER` (1), `CTX_ITEM` (2, the current item, for per-item directions and dots), host ids ≥ 16. A host context may have many values (5.9 contexts return arrays); each row is one value. A context that the run doesn't supply has no values: generators around it produce no items, and tests against it skip their items (5.9 behaviour for empty contexts).

`query_run` computes each option's **item bound** from its generator (grid `(trunc(2r/s)+1)²` per center value; donut rings × points or the space-between count; circle steps; cone `(trunc(range/distance) × steps) + context`; current location = values; pathing grid = grid; entities = entity count at run; perceived = `perception_perceived_bound`; composite = sum; context items = values), caps it at `max_items`, and reserves item, score and (with `RUN_DEBUG`) per-test value storage for the largest option. Steps never allocate. A generator that would exceed its reservation keeps the first items in generation order and sets `AGES_ENVQ_QINFO_TRUNCATED`.

### 4.4 Items

One record for every item type: position, rotation (identity for points), entity id (0 for points), score, validity, and the per-test values in debug runs. Entity items store the pose at generation, as 5.9 does for actor items when tests read them through the item type.

### 4.5 Query instance

The ported `FEnvQueryInstance` state, without pointers: option index, generator state (current composite child, projection cursor), current test index, `CurrentTestStartingItem`, the per-item scores and `TestResults` arrays, valid item count, the random stream (`ages::Rng`, seeded from the run seed or from (world seed, query handle)), status, frames stepped, requests issued, and the **pending request block**: what the last round asked for (kind, item range, context value range), so the next round reads results in the same order. A request block is a pure function of instance state, so an unanswered block is rebuilt identically next frame.

### 4.6 Perception

- A **listener** (`listener_create`) has a body entity, a team, a copied `ages_envq_listener_config` (dominant sense, forget flag, one `ages_envq_sense_config` per sense), a view point (`listeners_set_view`), and memory: per perceived entity, one stimulus per sense (5.9 `FActorPerceptionInfo`, `FAIStimulus`).
- **Senses** keep their 5.9 state: sight queries per (listener, target) with importance, last result, last seen location and age; delayed hearing stimuli; pending events per sense.
- **Defaults.** Zero config fields take these values. Sight: range 3000 cm, lose range 3500 cm, peripheral half-angle 90° (π/2), auto-success off (−1), backward offset 0, near clip 0. Hearing: range 3000 cm (5.9 constructor). Max age 0 = never expires (`NeverHappenedAge`). The sight values are the ones UE's editor shows for a new sight config; 5.9's code takes them from config files. The `affiliation` field has no default: 0 detects nothing, as 5.9's struct defaults for sight and hearing do. 5.9 touch defaults to "detect all", so the binding's default asset sets all three bits for touch, and the binding defaults sight and hearing to enemies (§9.2). `enabled` = 0 turns a sense off.
- **Teams.** 0..255, 255 = no team. Attitude = override table entry if any, else same team → friendly, different → hostile (5.9 `FGenericTeamId::DefaultTeamAttitudeSolver`). No team is hostile to everyone, as in 5.9.

## 5. The C ABI

### 5.1 Versioning and rules

- `AGES_ENVQ_API_MAJOR` 1, `AGES_ENVQ_API_MINOR` 0; the table starts with `size, version`. New functions go at the end with a minor bump; callers check `size`.
- Desc structs carry `size, version`; the library accepts older versions it knows and rejects newer ones with `AGES_ERR_VERSION`. Info structs are filled up to the caller's `size`.
- `AGES_ENVQ_STATE_SCHEMA` 1 for the state blob (§7).
- Handles: `ages_envq_world`, `ages_envq_query`, `ages_envq_listener` (64-bit, generation-checked; stale = `AGES_ERR_INVALID_HANDLE`). Entities and templates are host ids.
- No struct over 8 bytes passes by value; RANGE takes `const ages_envq_step_packet*`. Every pointer and count is validated; bad input never crashes.

### 5.2 Function table (32 entries)

| Group | Functions | Class |
|---|---|---|
| World | `world_create`, `world_destroy`, `tags_define`, `attitudes_set` | MAIN |
| Entities | `entities_upsert`, `entities_remove`, `entities_set_motion` | MAIN |
| Templates | `template_register`, `template_unregister` / `template_info` | MAIN / READ |
| Runs | `query_run`, `query_abort`, `query_release` | MAIN |
| Frame | `query_frame_begin` / `query_frame_slots` / `query_step_range` / `query_frame_end` | MAIN / READ / **RANGE** / MAIN |
| Outputs | `query_events_drain` / `query_info`, `query_results`, `query_debug_tests`, `query_debug_items` | MAIN / READ |
| Listeners | `listener_create`, `listener_destroy`, `listener_configure`, `listeners_set_view`, `listener_forget` / `listener_known` | MAIN / READ |
| Perception | `sense_events_push`, `perception_update_begin`, `perception_update_end`, `perception_events_drain` | MAIN |

The plugin descriptor answers `query("max_worlds")` etc. with the limits in the header, and advertises `AGES_CAP_STATE_SAVE`. It does not advertise `AGES_CAP_HOST_PARALLEL` before M4.

### 5.3 The host-query protocol (rounds)

Per frame, per world:

```
query_frame_begin(world, &slots)                     MAIN: freeze up to max_queries_per_frame running queries
for round = 0, 1, ...:
    query_step_range(&packet{round}, 0, slots)       RANGE, split across jobs as the host likes
    if every request_counts[s] == 0: break
    host executes requests[s * cap .. + count[s]]    batches; results[i] at the same index
query_frame_end(world, &finished)                    MAIN: finished queries -> events
```

- **Slots.** Running queries in handle order, starting after last frame's last slot (breadth-first, as 5.9's manager). `query_frame_slots` maps slots to handles (the binding uses it for debugging only).
- **One step.** Round 0 ignores `results`. Round r > 0 first applies the results of the slot's pending block, then runs the ported step loop: generator, then tests, until (a) it needs host answers (it writes up to `request_capacity` requests, records the block and returns), (b) the frame's `item_budget` is spent, or (c) the query finishes. Tests that need no host (distance, dot, tags) run within the same call.
- **Request order.** Items in iterator order, and for each item the context values in order. A trace test with 3 context values over 100 items is 300 requests, written `request_capacity` at a time.
- **Unanswered blocks.** The host must call a step round after every batch it executed. If it stops after a round that wrote requests, or a frame ends early, the block is dropped and rebuilt identically in round 0 of the next frame. The query never skips a check; it is only slower.
- **Single-result final condition.** 5.9 runs the last filter test item by item in score order and stops at the first pass. We send blocks of `request_capacity` items in score order and take the first pass in order: the same result, with at most `request_capacity − 1` extra requests answered.
- **Determinism.** Output depends only on the template, run desc, entity poses at each step, results, `request_capacity` and `item_budget`. It does not depend on how the host splits slots across jobs, or on time.
- **Cost.** One pass costs `ceil(requests / request_capacity)` rounds. Defaults for the binding: `request_capacity` 256, `item_budget` 4096, up to 4 rounds per frame.

Request kinds (`AGES_ENVQ_REQ_*`). Results: `hit`, `pos`, `value`, plus the `SKIP` flag.

| Kind | Asked by | Host does | Result |
|---|---|---|---|
| `TRACE_TEST` | trace test | sweep shape (`shape`, `extent`, `rot`) from `a` to `b` on `channel`, ignoring `ignore_a`/`ignore_b` entities' colliders | `hit` |
| `TRACE_HIT` | geometry projection, on-circle geometry trace | same, needs the position | `hit`, `pos` = shape centre at the hit |
| `OVERLAP` | overlap test | overlap `shape` at `a` (box/sphere/capsule), blocking only if flagged | `hit` |
| `NAV_PROJECT` | navigation projection, project test | nearest navigation point to `a` within `extent` (x, y horizontal, z along up); `filter` = query filter | `hit`, `pos` |
| `NAV_RAYCAST` | on-circle navigation trace | navigation raycast `a`→`b` | `hit`, `pos` = where it stopped (b if no hit) |
| `NAV_LEDGES` | on-circle over ledges | navigation raycast; on a hit, the host checks with geometry whether it's a wall (keep the hit point) or a ledge (drop) | `hit` = keep, `pos` |
| `PATH` | pathfinding tests, pathing grid | path `a`→`b`, no partial paths, within `max_distance` if > 0 | `hit` = found, `value` = cost or length (`REQF_PATH_COST`), `pos` = end |
| `VOLUME` | volume test | is `a` inside a volume of set `filter` (exact if `REQF_COMPLEX_VOLUME`) | `hit`; `SKIP` if the set is empty |
| `HOST_TEST` | host test | host test `filter` on the item at `a` (entity in `ignore_b`) | `hit` (bool tests) or `value`; `SKIP` |

The pathing grid asks one `PATH` per grid point from the context, with `max_distance` = grid half size × scan multiplier. That replaces 5.9's Recast flood fill. The kept points are the reachable ones within the path distance, the same as 5.9's polygon set.

### 5.4 Perception frame

```
listeners_set_view(views)                     MAIN, after the host moved its listeners
sense_events_push(events)                     MAIN, any time; queued
perception_update_begin(world, dt, los, cap)  MAIN: age, event senses, sight selection -> los requests
host executes the LoS batch                   RaycastCommand; collider -> owning entity
perception_update_end(world, results, n)      MAIN: apply sight, delayed stimuli, process -> events
perception_events_drain                       MAIN
```

Sight picks queries by score (age + importance; in-range sorted, out-of-range round-robin) until `max_los_per_update` requests are written. Queries that the radius or cone already decide need no request and don't count. A query is visible when the line isn't blocked or the blocking entity is the target. `HOST_VISIBILITY` targets answer `visible`, `seen_location` and `strength` themselves (5.9 `CanBeSeenFrom`). `count = 0` in `end` drops the checks without changing priorities.

## 6. Threading

- All MAIN functions run on one thread per context, never concurrently with any other envq call.
- `query_step_range` is RANGE: the host may split `[0, slots)` across jobs. A slot writes only its own instance, its own request slice and its own count. It reads the entity table, templates, perception memory (`perception_perceived`) and the packet's results. It never allocates and never calls back.
- `query_frame_slots`, `query_info`, `query_results`, `query_debug_*`, `template_info`, `listener_known` are READ: concurrent with each other and with RANGE.
- No library threads. **M4 option:** with `AGES_CAP_HOST_PARALLEL` and `AGES_HOST_FLAG_FRAME_PARALLEL`, `perception_update_begin` may fan the sight cone and radius pre-pass out through `host->parallel_for` over listeners, writing per-listener candidate arrays. Results must not depend on the split. Host API v2 already provides everything this needs; no ABI change.

## 7. Hot-swap and state

`state_save` writes, per world, in this order (fourcc, version 1):

| Chunk | Content | Flags |
|---|---|---|
| `EWLD` | world handle, resolved desc, attitude overrides, tag table, frame counter, slot rotation, RNG | REQUIRED |
| `EENT` | entity table (descs, ascending id) | REQUIRED |
| `ETPL` | template ids and a hash of each template, for the "same template?" check on load | — |
| `EQRY` | every instance: handle, run desc copy, contexts, params, status, option, generator state, test cursor, items, scores, test results, valid count, RNG, counters; no pending block (rebuilt) | — |
| `EQEV` | undrained query events | — |
| `ELIS` | listeners: handle, body, team, config, view, memory (stimuli per entity per sense) | — |
| `ESGT` | sight queries, list order, round-robin cursor, ages, last results, last seen locations | — |
| `EDLY` | delayed stimuli and pending sense events | — |
| `EPEV` | undrained perception events, perception time, aging accumulator | — |

Templates are context assets: the host registers them again before `state_load` (D6). Tag hierarchies are world state and travel in `EWLD`. On load, an instance whose template id is missing, or whose hash differs, ends `ABORTED` with an event. Handles keep their values across the swap (pools restored with their generations). Unknown chunks are skipped; a missing optional chunk leaves that part empty. `swaptest envq` must pass with queries mid-test and listeners mid-sight.

## 8. Axis and unit rules for ported code (enforced)

5.9 assumes Z up, X forward, centimetres, degrees. In `epic/`:

- **Planes and heights.** "2D" distance and dot (`Distance2D`, `CosineAngle2D`) project onto the plane orthogonal to `space.up`. "Z" distance is the signed component along up (`dot(context − item, up)`). Height offsets (trace item/context offsets, circle centre offset, projection up/down, post-projection offset, capsule half height) go along up.
- **Headings and rings.** Grid axes are `forward` and `right`. A yaw angle is about up, measured from forward toward right; donut and circle bisectors come from the context rotation's forward projected on the plane. Rotations from angles use `quat_axis_angle(up, a)`. Handedness flows from the host's `right`, never from a cross product sign assumption.
- **Box traces** face along `b − a` with up kept (5.9 `FQuat((End-Start).Rotation())`): the library builds `rot` from `space`.
- **Units.** Every 5.9 centimetre constant (defaults in the descs' comments, `HighImportanceQueryDistanceThreshold` 300, hearing range 3000, sight defaults) goes through `units.cm(x)` = `x × 0.01 / meters_per_unit`. Angles in descs are radians.
- **Grep gate.** `scripts/check_envq_axes.sh` fails on `.z`, `.Z`, `FVector::UpVector`, `ZAxisVector` or literal axis vectors in `native/systems/envq/epic/` unless the line ends with `// AGES-AXIS-OK: <reason>`.
- **Space-invariance test.** Every scenario runs in Z-up/cm/X-forward and in Y-up/m/Z-forward left-handed (and one right-handed variant). Results (selected item positions mapped back, scores, perception events) must agree within 1e-4 relative.

## 9. Unity binding (`Packages/com.twest.ages.envq`)

Depends on the Unity binding core. We create the package; until then a full `gen_bindings.py` run stops on the missing package folder, and we check the headers with an in-process parse (§10.3).

### 9.1 Runtime components

- **`AgesQueryWorld`** (one per scene, PlayerLoop after physics). It creates the world (space from the Unity convention: Y up, Z forward, left-handed, metres), pushes entity motion, runs query frames and perception updates, and executes request batches:
  - traces and overlaps → `RaycastCommand`, `SpherecastCommand`, `BoxcastCommand`, `CapsulecastCommand`, `OverlapSphereCommand`, `OverlapBoxCommand`, `OverlapCapsuleCommand` scheduled as jobs, results mapped collider → `AgesQueryEntity` id (an instance-id dictionary);
  - navigation (`NavMesh.SamplePosition`, `NavMesh.Raycast`, `NavMesh.CalculatePath` + corner length) on the main thread, capped per frame (`navRequestsPerFrame`, default 512); over the cap, the rest stay unanswered and are asked again next frame (§5.3);
  - a querier's own collider must be kept off the trace layers (e.g. `Ignore Raycast`): as in 5.9, a trace ignores the context and the item, not the querier, so it would block its own trace tests;
  - volumes → trigger colliders in a `AgesQueryVolumeSet`; host tests → `AgesHostTest` ScriptableObjects (C# delegate per item, main thread).
- **`AgesQueryEntity`**: registers a GameObject (team, category, tags, sight target flag, sight offset). Its `Transform` and `Rigidbody` velocity are pushed each frame.
- **`AgesPerception`** (listener): sense settings asset, team, view point (a `Transform`, default the camera height), C# events `OnPerceptionUpdated` / `OnForgotten`, and a `Known` list.
- **Reporters**: `AgesNoiseEmitter` (`MakeNoise(loudness, range, tag)`), damage and touch helpers (`AgesPerceptionEvents.ReportDamage/Touch`), team broadcast.
- **Running queries from C#**: `AgesQueryRequest` (asset, mode, querier, context values, parameters) → `QueryHandle` with an `OnFinished` callback and an awaitable. `RunNow` loops rounds within the frame (for editor tools and tests).

### 9.2 Assets (ScriptableObjects)

- **`AgesEnvQuery`**: options; each has a generator and a test list as `[SerializeReference]` objects (one C# class per kind mirroring the desc slots, authored in metres and degrees). Values can bind to a named parameter. It is cooked to an `ages_envq_template_desc` on load or change, and its id is a stable hash of the asset GUID.
- **`AgesQueryContext`**: a named host context with a provider (`Transform` list, tagged objects, a C# provider class).
- **`AgesSenseSettings`**: dominant sense, forget flag, per-sense settings with UE-like defaults (sight 30 m / 35 m / 90°, hearing 30 m, affiliation = enemies for sight and hearing, all for touch).
- **`AgesTeamTable`**: team names and attitude overrides.

### 9.3 Editor tools

- **Query tester** component (the EQS testing-pawn idea): runs an `AgesEnvQuery` in edit mode every change; gizmos colour items by score, mark filtered items and the winner; per-item test values in a tooltip from `query_debug_items`.
- **Query debugger window**: live queries in play mode, per-test table, frame and request counts.
- **Perception debugger**: sight cones and radii, last seen locations, stimulus ages per listener.
- **Validation**: template validation errors in the inspector (calls `template_register` on a scratch context).

### 9.4 Import

No import from Unreal assets. Optional later: a JSON importer for templates exported by a project's own tool.

### 9.5 Test sample (`Assets/AgesSamples/EnvQuery/`, validators under `Tests/`)

One scene with a NavMesh, cover walls and five agents:
1. **Cover finding**: donut around the querier, navigation projection, trace test to the threat (filter: hidden), distance to querier (score, inverse), dot to the threat (score). The agent moves to the result.
2. **Flee**: pathing grid, path length test, distance from the threat (score).
3. **Guard**: sight + hearing listener; a noise emitter distracts it; it forgets after max age.
4. **Team sharing**: a guard broadcasts a seen enemy to its team.
5. **Hot-swap**: reload the native library mid-query and mid-sight; results continue.

The validator logs `AGES-PASS`/`AGES-FAIL` per scenario, in one batch run with screenshots.

## 10. Tests

### 10.1 Native (ctest, `ages_envq_*`)

- **Ported maths, unit level:** iterator `SetScore` (each filter type, bool and float, the average/min/max/multiply context ops), `NormalizeItemScores` (both bases, clamps, reference value, every equation, negative factors), `NormalizeScores`, sort stability, random-best picks with a fixed seed, test auto-sort order. Expected values are computed by hand from the 5.9 code and written into the test with a comment naming the 5.9 function.
- **Generators:** item counts and positions for each kind and its edge cases (zero spacing → no items, arc wrap-around, spiral, cone step clamps, composite with mixed types).
- **Protocol:** answering in one round versus `request_capacity` 1 gives identical results; dropping a round makes the next frame re-ask identical requests; budget 1 versus unlimited gives identical results over more frames.
- **Perception:** each sense's rules, aging and expiry, forgetting, dominant sense, notify modes, team attitudes with overrides.
- **Robustness:** every function with bad handles, null pointers, huge counts; a template fuzzer (random descs, must never crash); state blob fuzz (truncations, bit flips).
- **`swaptest envq`** mid-query and mid-sight.

### 10.2 CLI scenarios (`native/hosts/cli/scenarios_envq.c`)

A toy world: axis-aligned boxes for collision (exact sweeps for line, sphere, box, capsule against boxes), a grid navigation map with blocked cells (projection, raycast, A* paths with cost = length), volumes. Scenarios: cover finding, flee, 200 agents querying every 0.5 s, 64 guards with sight and hearing. Each folds results into the run hash, so the hot-swap and determinism runs compare.

### 10.3 Headers and bindings

- `distrobox enter ages-build -- bash native/tests/headers/check_envq_headers.sh` → `AGES-PASS envq headers`.
- Until We add the package: the in-process check (`import gen_bindings; Model().parse(h); emit_cs(...)`, layout dump compiled and run). With the package: `python3 scripts/gen_bindings.py --check`.

### 10.4 Cross-OS

Linux (gcc and clang) and Windows (MinGW) builds produce the same scenario hashes; `-ffp-contract=off`, no fast-math, `ages::dmath` square roots.

## 11. Licence, names and records

### 11.1 Folders

Derived code only in `native/systems/envq/epic/`. Every derived file starts with the AGES derived-file header naming the original 5.9 paths, then Epic's two notice lines unchanged ("Copyright Epic Games, Inc. All Rights Reserved." and "Use of this file is governed by the Unreal Engine End User License Agreement…"). No MIT or SPDX tag on them. Own code in `src/`, `tests/`, the CLI scenario and C# is MIT, and never includes an `epic/` header except from `src/` glue.

### 11.2 SOURCES.md

Every track adds its ported files to its section of `docs/SOURCES.md`: UE path, 5.9.0, tag, commit, what changed.

### 11.3 Names

No "EQS", "Environment Query System", "AI Perception", "Unreal" or other Epic product names in type, package, namespace, file or UI names. "EQS-style" in docs is fine. Rename ported types to our style (`ages::envq::QueryInstance`, not `FEnvQueryInstance`).

## 13. Third-party

None. Navigation and collision stay in the host.

## 14. Risks and open questions

**Risks**

1. **Request rounds (top).** A query with projection + trace + pathfinding needs at least three rounds; with 4 rounds per frame and capacity 256, a 1000-item donut takes 2–3 frames. Mitigation: We measure rounds and frames per scenario (§10.2). The binding exposes rounds and capacity. Expensive tests go last (5.9's sort already does this).
2. **NavMesh on the Unity main thread.** `CalculatePath` per item is slow (pathing grid, pathfinding tests). Mitigation: per-frame nav cap with re-ask (§5.3), and the docs steer designers to filter with cheap tests first. Later: `phys`/navigation system requests in jobs.
3. **5.9 behaviour changes we make on purpose** (each documented in code at the site): contexts read at run (D5); item budget instead of a clock (D4); sight results in the same update instead of next frame; single-result final test in blocks; pathing grid by bounded paths instead of a polygon flood (same kept set when path costs are lengths).
4. **Collider → entity mapping** in the host decides "the line hit the target itself". A wrong map makes every target invisible. The binding validator checks it.
5. **Determinism** over float maths with different compilers: same rules as other systems (§10.4).

**Open decisions**

- Q1. Package and namespace: keep `com.twest.ages.envq` / `Ages.Envq`, or add a `gen_bindings.py` SYSTEMS entry (e.g. `envquery` / `Ages.EnvQuery`)? Default: keep.
- Q2. Sight defaults (§4.6): UE's editor values (30 m / 35 m / 90°), since 5.9 code has none. OK?
- Q3. Missing named parameters read as 0 (5.9). Should we report them (status `MISSING_PARAM`, reserved) instead?
