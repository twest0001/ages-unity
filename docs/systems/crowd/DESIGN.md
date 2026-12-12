# Crowds + lane graph: design (ages_crowd)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **crowd**. It gives a game a **lane graph** (sidewalks, roads, crossings), **agents** that walk it while avoiding each other, and **level of detail** so thousands of them stay affordable. The model is UE 5.9's ZoneGraph plus the movement, LOD and representation parts of Mass.

It does **not** port an entity component system. Unity has DOTS Entities; `ages_crowd` keeps its agents in its own fixed table and hands the host flat arrays of poses. A DOTS project can copy those arrays into entities; a GameObject project can ignore DOTS entirely.

| Contract | Who | What it is |
|---|---|---|
| `native/systems/crowd/include/ages/ages_crowd.h` | public ABI (ours, MIT) | Function table, graph authoring input, agent and LOD parameters, outputs, events |
| `native/systems/crowd/src/crowd_internal.h` | internal (ours, MIT) | The in-memory lane graph, world and agent table shared by the two native tracks |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched into the local UE 5.9.0 source tree (section 10).

## 0. Decisions at a glance

1. **One library, `ages_crowd` (system name `crowd`)**, one package, `com.twest.ages.crowd`.
2. **No ECS.** Agents are rows of a structure-of-arrays table with a fixed capacity chosen at world creation. Agent handles are generation-checked ids; the row index (`slot`) is stable for an agent's life, so the host can index its own parallel arrays with it.
3. **Fixed frame pipeline:** `step_begin` (MAIN) → `lod_range` (RANGE) → `lod_commit` (MAIN) → `follow_range` → `steer_range` → `move_range` (RANGE) → `step_end` (MAIN). A single-threaded host calls `step` (MAIN), which runs the same pipeline.
4. **Double buffering for neighbours.** `step_begin` snapshots position, velocity and radius and builds a hash grid from the snapshot. RANGE phases read only the snapshot and the graph, and write only their own rows, so results do not depend on the split or the worker count.
5. **Deterministic** (`AGES_CAP_DETERMINISTIC`): per-agent xoshiro128** streams, `ages_core` maths, events and tracking updates applied in slot order.
6. **Lanes are an asset.** The editor cooks lane shapes and lane profiles into a blob (`graph_build`); the runtime registers the blob (`graph_register`). The host re-registers it on hot-swap (ARCHITECTURE section 3 step 4).
7. **Behaviour stays outside.** The library knows goals (stand, wander, go to a lane point) and reports events. State trees (`hsm`) and smart objects (`sobj`) are connected by the host; no library links another.
8. **Host units, host axes.** All lengths are host units and every vector is in host space. Ground-plane maths uses `ages_space.up`; left and right come from `ages_space.handedness`. Defaults are UE's centimetre values converted with `meters_per_unit`.

## 1. Scope and milestones

| M | Content |
|---|---|
| **M1** | Lane graph from spline shapes (lane profiles, tags, tessellation, in/out/adjacent links); graph queries; agents that wander and go to a point; lane following; steering; agent and obstacle avoidance; orientation smoothing; viewer-based LOD with hysteresis and count caps; representation choice; hot-swap; Unity authoring, spawning and rendering |
| **M2** | Queue slots at closed lanes (done, native `queue` test); polygon shapes (intersections, with curved turn lanes); lane open/closed state; crossings with waiting slots; density-weighted lane choice; A* lane paths (`find_path`) |
| **M3** | Disturbances (danger areas, escape lanes, fleeing); moving-obstacle lane blocking; several graphs per world (streaming); optional DOTS adapter sample |

**Left out, and why**

| UE code | Why |
|---|---|
| `MassEntity` (archetypes, processors, fragments) | Duplicates Unity DOTS (scope row 26). Read only to understand the processors |
| `MassSpawner`, `MassSimulation` scheduling, `MassSignals` | The host spawns and schedules |
| `MassReplication`, `MassAIReplication`, MassCrowd bubble and replicator | Networking belongs with `repl` (row 43) |
| `MassSmartObjects`, MassAI behaviour (state tree tasks) | The host connects `sobj` and `hsm`. The wander and wait-slot *rules* are ported as plain functions |
| `MassNavMeshNavigation`, nav corridors | Unity AI Navigation covers navmesh; navigation extras are row 41 |
| `InstancedActors`, `MassActors`, ISM and skinned-mesh components | Unity rendering and pooling are the binding's job |
| `MassMovement` spring movement, velocity randomiser | Example movement; plain integration is enough |
| `MassEQS`, character trajectory | Rows 11 and the motion matching track |
| Every editor, debug and test module | Not a runtime library; our editor tools are our own |

## 2. Port map (UE 5.9 → AGES)

**PORT** algorithm ported into `native/systems/crowd/epic/`, renamed, engine types removed. **ADAPT** ported but restructured. **OWN** our code. **SKIP** not used. Paths are relative to `Engine/Plugins/`.

| Source | Decision | Notes |
|---|---|---|
| `Runtime/ZoneGraph/Source/ZoneGraph/Public/ZoneGraphTypes.h` | ADAPT | Storage layout (zones, lanes, points, progressions, up and tangent vectors, links), tag masks and filters, link types and flags |
| `…/Private/ZoneGraphQuery.cpp` | PORT | Lane length, location at distance, advance, nearest point, overlaps, linked lanes. Z-up literals → `space.up` |
| `…/Private/ZoneGraphBuilder.cpp` | ADAPT | Per-shape lane append, link creation between shape end points and adjacent lanes. Component registration SKIP |
| `…/Private/ZoneShapeUtilities.cpp` | ADAPT | M1: cubic Bézier flattening, lane offsets with mitres, spline tessellation, progressions. M2: polygon lane connections (slot fitting, Dubins and intersecting turn paths) |
| `…/Public/ZoneGraphAStar.h`, `Private/ZoneGraphAStar.cpp` | ADAPT | Neighbour rules and cost; our own binary heap |
| `…/Private/ZoneGraphBVTree.cpp` | OWN | A uniform grid over zone bounds is enough and simpler to fuzz |
| `Runtime/ZoneGraphAnnotations/…/ZoneGraphDisturbanceAnnotation.cpp` | PORT (M3) | Escape graph and spans; annotation component framework SKIP |
| `AI/MassAI/Source/MassZoneGraphNavigation/Private/MassZoneGraphNavigationFragments.cpp` | PORT | Cached lane window (5 points) and short path (3 points): `CacheLaneData`, `RequestPath`, `RequestStand` |
| `…/MassZoneGraphNavigationProcessors.cpp`, `…Utils.cpp` | ADAPT | Path advance, lane switching at the end of a short path, off-lane approach |
| `AI/MassAI/Source/MassNavigation/Private/MassSteeringProcessors.cpp` | PORT | Move-target steering, standing steering |
| `…/MassAvoidanceProcessors.cpp` | PORT | Moving avoidance (environment edges, predictive and separation forces, start/end of path fades) and standing "ghost" avoidance |
| `…/MassSmoothOrientationProcessors.cpp`, `MassNavigationProcessors.cpp` | PORT | Orientation smoothing, off-LOD handling |
| `Runtime/MassGameplay/Source/MassLOD/Public/MassLODCalculator.h`, `MassLODLogic.h`, `MassLODTickRateController.h` | PORT | Distance and frustum LOD with hysteresis, max counts, visibility distances, variable tick rate |
| `Runtime/MassGameplay/Source/MassRepresentation/Private/MassRepresentationProcessor.cpp` | ADAPT | Only the representation decision (LOD → type, keep-low-res, previous-type rules). Actor spawning and ISM updates are the binding |
| `Runtime/MassGameplay/Source/MassMovement/Private/MassMovementProcessors.cpp` | PORT | Force and velocity integration |
| `AI/MassCrowd/Source/MassCrowd/Private/MassCrowdSubsystem.cpp` | PORT | Lane tracking counts, branching density, waiting areas and slots, lane state |
| `…/MassCrowdNavigationProcessor.cpp`, `Tasks/MassZoneGraphFindWanderTarget.cpp`, `Tasks/MassCrowdClaimWaitSlotTask.cpp` | ADAPT | Lane-change tracking, weighted next-lane choice, wait-slot claim, as plain functions |
| `…/ZoneGraphCrowdLaneAnnotations.cpp`, `MassCrowdVisualizationLODProcessor.cpp` | ADAPT | Lane state tags; crowd LOD settings |

No `.tps` third-party notice was found among the fetched folders (A re-checks and records the result in `docs/SOURCES.md`). Nothing on the scope document's never-port list is touched. No Epic product name (Mass, ZoneGraph, …) appears in our names; the prefix is `ages_crowd_`.

**Patents.** No technique here is on the scope document's flagged list. The EULA still gives no patent licence (scope section 2.1).

## 3. Model

### 3.1 Lane graph

```
shape (spline or polygon) ── zone ── lanes ── points (position, tangent, up, distance along lane)
lane ── links: outgoing | incoming | adjacent (left/right, merging, splitting, opposite)
lane ── width, tag mask (32 bits), start/end entry id
```

- A **lane profile** is an ordered list of up to 16 lanes, each with a width, a direction (forward, backward, none = spacer) and a tag mask.
- **Tags** are bit indices 0–31. The host owns the names.
- A graph is immutable once built. Runtime state (open/closed, occupancy, escape data) lives in the world.

### 3.2 Agents

| Group | Fields |
|---|---|
| Identity | handle, slot, user id, agent type, seed |
| Pose | position, rotation, velocity, desired velocity, force |
| Lane | lane index, distance along lane, cached lane window, short path, next lane and exit type |
| Goal | `STAND`, `WANDER`, `GOTO_LANE_POINT` (M2), with desired speed and arrival state |
| LOD | LOD (high, medium, low, off), visibility, significance, tick accumulator, representation type |
| Flags | enabled, off lane, waiting, fleeing |

**Agent types** (registered like assets, so they survive a swap by re-registration) hold radius, speeds, reaction times, avoidance parameters, orientation smoothing and the representation per LOD.

### 3.3 Pipeline

| Phase | Thread | Work |
|---|---|---|
| `step_begin(dt, viewers)` | MAIN | advance time, snapshot neighbour data, build the hash grid, prepare LOD viewers, expire disturbances |
| `lod_range` | RANGE | per agent: distance to viewers and frustum, raw LOD with hysteresis, visibility |
| `lod_commit` | MAIN | apply count caps in significance order, choose representation, mark which agents tick this frame |
| `follow_range` | RANGE | cache lane data, request or advance short paths, pick the next lane when wandering, produce a move target |
| `steer_range` | RANGE | steering force, environment and agent avoidance |
| `move_range` | RANGE | integrate, clamp to lane height, smooth orientation |
| `step_end` | MAIN | apply lane changes to occupancy, grant waiting slots, emit events |

Off-LOD agents advance along their lane without steering or avoidance, at the variable tick rate.

## 4. C ABI

See `ages_crowd.h` for the exact declarations. Summary:

| Group | Functions | Thread |
|---|---|---|
| Defaults | `default_agent_type`, `default_lod_params` | READ |
| Graph assets | `graph_build` (cook to a blob), `graph_register`, `graph_unregister`, `graph_info` | MAIN / READ |
| Graph queries | `find_nearest_lanes`, `lane_locations`, `lane_info`, `lane_links`, `lane_points`, `find_path` | READ |
| Agent types | `agent_type_register`, `agent_type_unregister` | MAIN |
| World | `world_create`, `world_destroy`, `world_set_lod_params` | MAIN |
| Agents | `agents_create`, `agents_destroy`, `agents_set_goal`, `agents_teleport`, `agents_get` | MAIN / READ |
| Environment | `obstacles_set`, `lanes_set_open`, `disturbance_add` | MAIN |
| Frame | `step`, `step_begin`, `lod_range`, `lod_commit`, `follow_range`, `steer_range`, `move_range`, `step_end` | MAIN / RANGE |
| Output | `write_poses_range` (transforms and states by slot), `events_drain`, `world_stats`, `lane_occupancy` | RANGE / MAIN / READ |

- Capabilities: `STATE_SAVE | BATCH_JOBS | DETERMINISTIC | DEBUG_SNAPSHOT`.
- System errors: `-100 AGES_CROWD_ERR_NO_PATH`, `-101 AGES_CROWD_ERR_PHASE` (pipeline called out of order).
- **State blob** (schema 1): chunks `WRLD` (worlds, time, LOD params), `AGNT` (agent rows), `LANE` (lane state, waiting slots), `DSTB` (disturbances). Graphs and agent types are not saved; the host re-registers them first. All `REQUIRED` except `DSTB`.
- Blobs (graph and state) are untrusted: every count, offset and index is checked.

## 5. Unity binding (`Packages/com.twest.ages.crowd`)

| Area | Types |
|---|---|
| Authoring assets | `LaneProfile`, `LaneTagSet`, `CrowdAgentType` (representation per LOD: pooled prefab, low prefab, instanced mesh + material, none), `LaneGraphAsset` (cooked blob) |
| Components | `LaneShape` (spline points with tangent handles, profile, tags), `LaneGraphBuilder` (collects shapes and cooks), `CrowdWorld`, `CrowdSpawner`, `CrowdViewer` (on a camera), `CrowdObstacle` (player, vehicles), `LaneGate` (traffic lights: open/close lanes), `CrowdDisturbanceSource` |
| Runtime | `CrowdRuntime` (system handle, job chain of the RANGE entries, event dispatch), `CrowdPresenter` (prefab pools; `Graphics.RenderMeshInstanced` for instanced agents) |
| Host glue | `UnityEvent`/C# events for arrived, waiting and lane changes; a sample drives an `hsm` machine and claims `sobj` slots from them |

**Rendering** uses Unity's own APIs; the package adds no render pass. Animated instanced agents (vertex animation textures) are out of scope for M1: far agents use a static mesh.

**Editor tools** (`docs/EDITOR-UX.md`, built on `com.twest.ages.editor`):
- **Lane Shape tool** (`EditorTool`): add, move and delete points and tangent handles in the Scene view, with Undo and snapping to colliders.
- **Lanes overlay**: draws lanes with direction arrows, coloured by tag or open/closed state; broken or unconnected ends marked.
- Inspectors for every asset and component; `LaneProfile` has a cross-section preview.
- `LaneGraphBuilder` inspector: Cook button, `CookStatusView`, validation list with fixes (shape with one point, ends within snap distance but not joined, profile mismatch).
- **Crowd Debugger** window (`Window/AGES/Crowd/Crowd Debugger`): library status, counts per LOD and representation, selected agent's lane, path and forces, event log.
- Menus: `GameObject/AGES/Crowd/…`, `Assets/Create/AGES/Crowd/…`, `Tools/AGES/Crowd/Cook All Lane Graphs`. Icons for every type.

## 6. Dependencies on `main`

| Needs | Used for |
|---|---|
| `ages_core`, `ages_abi.h`, `ages_plugin.h`, loader, `ages_host_cli` | the library |
| `com.twest.ages`, `com.twest.ages.editor`, `scripts/gen_bindings.py` | the binding and editor tools |
| `sobj`, `hsm` (optional, **host-side only**) | sample behaviour; no link dependency |

The scope also lists `nav`. Nothing here needs it: agents move on lanes, and off-lane movement is a straight line back to the lane.

## 7. Tests and validator

**Native ctests** (`native/systems/crowd/tests/`):

| Test | Checks |
|---|---|
| `graph` | build from shapes; point counts, progressions, links (in, out, adjacent, left/right); corrupt blobs rejected |
| `query` | nearest lane, location at distance, advance across links, A* on a grid of streets |
| `follow` | one agent wanders 10,000 frames without leaving its lane width |
| `queue` | agents stopped by a closed lane hold queue slots, stay a diameter apart, and leave when it opens |
| `avoid` | head-on and crossing pairs never overlap by more than 10 % of a radius; standing agents yield |
| `lod` | hysteresis does not flicker at a boundary; count caps hold; off agents still progress |
| `determinism` | same result with 1, 3 and 17 range splits, in any range order |
| `state` | save, load into a fresh context, continue: identical to an uninterrupted run |
| `space` | the same scene in Y-up left-handed metres and Z-up right-handed centimetres gives the same result after mapping |
| `fuzz` | random blobs and arguments never crash |

Also `native/tests/headers/check_crowd_headers.sh` (C11 and C++17, both compilers), a `scenarios_crowd.c` for `ages_host_cli` with a mid-run hot-swap, and `scripts/check_unloadable.sh`.

**Unity validator** `Ages.Crowd.Editor.CrowdValidation.Run` (batch mode): ABI sizes against `layout_dump`, cook a sample graph, spawn 1,000 agents, step 600 frames, check that they moved and stayed on lanes, swap the library, check state kept. Logs `AGES-PASS`/`AGES-FAIL`.

**Performance target** (to be measured, not yet known): 5,000 agents under 2 ms of worker time per frame on the development PC.

## 8. Licensing

- Derived code lives only in `native/systems/crowd/epic/`, with the derived-file header and Epic's notices. No C# is expected to be ported; if any is, it goes in `Packages/com.twest.ages.crowd/Runtime/EpicDerived/`.
- Public header, internal header, `src/`, tests and C# are our own code, MIT. Only `src/` may include headers from `epic/`.
- The package contains a binary with derived code: it ships the EULA text, the fork notice and the credits rule (ARCHITECTURE section 1a).

## 9. Risks

| Risk | Handling |
|---|---|
| The port is large (about 45k lines of source read, perhaps 10–12k ported) | M1 uses spline shapes only; polygon intersections are M2 |
| Polygon turn-lane generation is intricate | Port with golden tests on a few intersections before wiring Unity |
| Avoidance feel depends on UE's cm-scaled constants | Keep defaults in cm internally and convert once; `space` test |
| Instanced agents without animation look static | Stated limit of M1; vertex animation textures later |
| Overlap with DOTS | No ECS port; the table is private and small |
