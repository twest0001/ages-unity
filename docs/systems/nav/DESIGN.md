# Nav: design (`ages_nav`)

Awesome Game Engine Systems (AGES): navigation. The design covers a tiled navigation mesh with streaming and incremental rebuild, batched path queries, nav links with reservation, path following, a path corridor, and local avoidance.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.
>
> **Source rows.** `Runtime/NavigationSystem`, `Runtime/Navmesh`, `Experimental/NavCorridor` and the AIModule navigation files had not been read when §2 was first written, so the file names and contents in the unmarked rows of §2.2 were not checked against the source. The `MassNavigation` plugin was read; its rows are in §2.1.

Contracts:

| Header | Who | What it is |
|---|---|---|
| `native/systems/nav/include/ages/ages_nav.h` | public ABI (our code, MIT) | Handles, parameter blocks, frame input and output, function table |
| `native/systems/nav/epic/internal/ages/epic/ages_nav_epic.h` | internal, derived (EULA only) | C interface of the ported avoidance, steering, path-following and corridor code |

---

## 0. Decisions at a glance

1. **Upstream Recast/Detour (zlib) is the navmesh.** It is vendored unmodified in `native/third_party/recastnavigation/`. UE's `Navmesh` module is a modified copy of it and is **not ported**.
2. **The library owns its own nav world.** Unity's AI Navigation navmesh is not readable or writable at tile level from native code, so `ages_nav` runs beside it. Projects pick per agent. Nothing replaces or patches Unity's package.
3. **What AGES adds over AI Navigation:** tile-level streaming, build-around-invokers, budgeted dirty-tile rebuild, smart links with reservation and traversal events, path following decoupled from movement (it outputs a desired velocity), a clearance corridor, and tunable force-based avoidance.
4. **The agent never moves itself.** Output is desired velocity, facing and state. The host applies it to a Transform, a CharacterController, a Rigidbody or `ages_move`.
5. **One RANGE phase per frame.** `update_begin` (MAIN) builds the neighbour grid and picks the path budget; `update_range` (RANGE) finds paths, follows, builds corridors and avoids, one item per agent; `update_end` (MAIN) writes results and events. Results do not depend on the split.
6. **Tile builds are jobs.** `build_begin` copies the geometry, `build_range` builds one tile per item, `build_end` swaps the tiles in. No callbacks into the host.
7. **Two kinds of tiles.** *Asset tiles* come from a cooked, host-registered blob and are never saved in state. *Dynamic tiles* (built at run time) are saved.
8. **Metres in the settings, host units for positions.** Fields ending `_m` are converted with `ages_space.meters_per_unit`. Recast is Y-up; the library maps `(right, up, forward)` to Recast's `(x, y, z)` and flips triangle winding when that mapping is a reflection.
9. **Not marked deterministic in v1.** Recast and Detour call libm. Track A measures it before anyone sets `AGES_CAP_DETERMINISTIC`.

---

## 1. Scope and milestones

| M | Content | Tracks |
|---|---|---|
| M1 | Vendored Recast/Detour, plugin, settings, tile build, cooked tile asset, world, path find / raycast / project, state, swap test | A, C |
| M2 | Agents: path following, steering, arrival and block detection, corridor, avoidance; Unity components and gizmos | A, B, C, D |
| M3 | Nav links (smart: enable, capacity, traversal events), area volumes and query filters, dirty-area rebuild, streaming of tile assets | A, C, D |
| M4 | Invokers, debugger window, `stream` and `move` bridges, "convert AI Navigation components" fix, sample scene | C, D |

**Left out, and why**

| Left out | Why |
|---|---|
| `Runtime/Navmesh` (modified Recast, Detour, DetourCrowd, DetourTileCache) | Upstream is used directly (SCOPE-ALL §5). UE's extensions (cluster graph, hierarchical path test, link generation) are not reproduced |
| DetourCrowd and DetourTileCache | One avoidance model (below). Dynamic obstacles are handled by rebuilding the affected tiles |
| Detour-crowd manager and crowd following component (AIModule) | Wraps DetourCrowd |
| RVO avoidance manager (`Engine/Private/AI/Navigation`) | Older model; superseded by the force-based one |
| `UObject` nav system plumbing: octree of components, supported-agent registration, async path query delegates, nav data actors, world-partition builder commandlets | Engine glue. The host registers geometry itself |
| Behaviour-tree "Move To" tasks, AI controller, perception, EQS | Rows 11 and 47 |
| `ZoneGraph`, `MassCrowd`, Mass LOD and representation | Row 26 `crowd`, which may reuse our avoidance code |
| Mass smooth orientation, the standing "ghost" avoidance | M5 if wanted; v1 stationary agents only receive separation |
| Navmesh link auto-generation | Later; authored links only |

---

## 2. Port map (UE 5.9 → AGES)

Source: tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Paths relative to `Engine/`. **PORT** algorithm ported into `epic/`; **ADAPT** ported but restructured; **OWN** our code; **UPSTREAM** third-party library; **SKIP** not used.

### 2.1 Read

`MN` = `Plugins/AI/MassAI/Source/MassNavigation`.

| File | Decision | Notes |
|---|---|---|
| `MN/Private/MassAvoidanceProcessors.cpp` (1412 lines): `UMassMovingAvoidanceProcessor::Execute` | **PORT** → `epic/nav_avoidance.cpp` | **Written, not compiled.** Environment-edge predictive force and separation force, agent separation and closest-point-of-approach force, forced normal around non-avoiding agents near walls, fades at the start and end of a path, standing-agent scale, 6-collider limit. Z-up and `FVector2D` become the host ground plane. Debug drawing dropped |
| `MN/Public/Avoidance/MassAvoidanceFragments.h` (`FMassMovingAvoidanceParameters`, `FNavigationAvoidanceEdge`) | **PORT** → `ages_nav_avoid_params` | Defaults and clamps. cm → m, stiffness (cm/s²) → m/s² |
| `MN/Private/MassSteeringProcessors.cpp`, `Public/Steering/MassSteeringFragments.h` | **ADAPT** → `epic/nav_steering.cpp` | Look-ahead steering with reaction time, slow-down at the end of the path, dead zone and low-speed clamp when standing. Parameters read; the processor body must be read by Track B before porting |
| `MN/Public/MassNavigationFragments.h` (move target: action, intent at goal, distance to goal) | **ADAPT** | The move-target idea becomes the follower's output to steering |

### 2.2 Planned rows (the full 5.9.0 source is now local; unmarked rows are still unread)

| Expected file | Decision | Notes |
|---|---|---|
| `Source/Runtime/AIModule/{Classes,Private}/Navigation/PathFollowingComponent.{h,cpp}` (verified present) | **ADAPT** → rules in `epic/nav_follow_rules.cpp`, follower in `src/nav_follow.cpp` | Ported: goal reach test (1.1 x agent radius), segment passed test (overshoot or 5% of radius), blocked from samples (0.1 m, 0.5 s, 10). Own: states, link pause, look-ahead, replan |
| `Plugins/Runtime/NavCorridor/Source/NavCorridor/**` (verified present) | **PORT, part** → `epic/nav_corridor.cpp` | Ported: nearest location, advance, constrained visibility. Not yet: corridor building from navmesh edges (`src/nav_corridor.cpp` is our simpler stand-in) |
| `Source/Runtime/NavigationSystem/**` (`NavigationSystem.cpp`, `NavMeshBoundsVolume`, `NavAreas`, `NavFilters`, `NavLinkCustom*`, `NavigationInvoker*`, dirty areas controller) | **ADAPT** → rules only, in `src/` and `epic/` | Partly read. Dirty areas (`NavigationDirtyAreasController`): kept as a list, handed on at 60 Hz, clipped to the invokers' seed bounds when invokers are used; `NavSurface` keeps overlapping boxes merged and distant ones apart (own). Invokers: generate 30 m, remove 50 m, removal radius never below generation; ours only generates, **tile removal is not done**. Areas: default cost 1 (same here), entry cost default 0; **ABI v1 has no entry cost**. Still unread: `NavFilters`, `NavLinkCustom*`, `NavMeshBoundsVolume`, tile budget |
| `Source/Runtime/NavigationSystem/**/RecastNavMeshGenerator.cpp`, `RecastNavMesh*Chunk*` | **SKIP** (reference only) | Our generator drives upstream Recast's documented tiled pipeline |
| `Source/Runtime/AIModule/**/NavLinkProxy*` | **ADAPT** | Smart-link fields only |

Read from a local copy; nothing needs fetching.

---

## 3. Folders

```
native/systems/nav/
  CMakeLists.txt                              A
  include/ages/ages_nav.h                     lead
  epic/internal/ages/epic/ages_nav_epic.h     lead
  epic/nav_avoidance.cpp                      B
  epic/nav_steering.cpp                       B
  epic/nav_follow_rules.cpp                   B
  epic/nav_corridor.cpp                       B
  src/nav_follow.cpp  nav_corridor.cpp        B (our own)
  src/nav_plugin.cpp  nav_world.cpp  nav_build.cpp  nav_query.cpp
      nav_asset.cpp   nav_links.cpp  nav_agents.cpp nav_state.cpp   A
  tests/                                      A (core_*), B (steer_*), C (contract_*, swap_*)
native/third_party/recastnavigation/          A (unmodified upstream + License.txt)
native/hosts/cli/scenarios_nav.c              C
Packages/com.twest.ages.nav/                  D
  Runtime/Generated/AgesNav.g.cs              gen_bindings.py
  Runtime/  Editor/  Tests/Editor/  Documentation~/  Plugins/<os>/x86_64/
Assets/AgesSamples/Nav/                       D
```

---

## 4. The C ABI

Full contract: `ages_nav.h`. System name `nav`, API 1.0, state schema 1.

**Objects.** `ages_nav_world` (one agent type: one radius/height/climb/slope, one tiled navmesh, its agents and links), `ages_nav_agent`, `ages_nav_link`, `ages_nav_build` (an in-flight tile build). A project with two agent sizes creates two worlds.

**Groups of calls** (threading in brackets):

| Group | Functions |
|---|---|
| Setup | `settings_default`, `avoid_params_default`, `agent_params_default`, `filter_default` [READ]; `world_create`, `world_destroy`, `world_set_filter`, `world_set_avoid_profile` [MAIN] |
| Tile assets | `asset_register`, `asset_unregister` [MAIN]; `world_add_asset_tiles`, `world_remove_tiles` [MAIN]; `world_cook` [MAIN, offline] |
| Building | `build_begin` [MAIN]; `build_range` [RANGE]; `build_end`, `build_cancel` [MAIN] |
| Queries | `query_paths`, `query_points`, `query_rays` [RANGE over a batch]; `world_get_info`, `tiles_read`, `tiles_in_bounds`, `tile_read_mesh` [READ] |
| Links | `link_add`, `link_remove`, `link_set_enabled` [MAIN] |
| Agents | `agent_add`, `agent_remove`, `agent_set_params`, `agents_move`, `agents_stop`, `agents_finish_link` [MAIN] |
| Frame | `update_begin` [MAIN]; `update_range` [RANGE]; `update_end` [MAIN] |
| Tools | `agent_read_path`, `agent_read_corridor`, `debug_snapshot` [READ] |

**Frame.**

```
update_begin(world, dt, agent_states[]) -> job_count        MAIN
update_range(world, begin, end, worker)  x N                RANGE
update_end(world, outputs[], events[])                      MAIN
```

The host reports each agent's real position and velocity in; the library returns desired velocity. Agents the host does not report keep their last state.

**Events:** path found / failed, arrived, blocked, off navmesh, link reached (with link handle, entry and exit), link lost, aborted. A smart link pauses following until `agents_finish_link`.

**Limits** (also answered by `query()`): 64 worlds, 65 536 agents and 65 536 links per world, 256 path points per agent, 16 wall edges per agent, 6 colliders per avoidance step, 8 agent area-filter slots per world, 64 area ids (Detour's limit).

**Untrusted data.** `dtNavMesh::addTile` trusts its input. The loader of cooked tiles and of state must validate every count, offset and index in each Detour tile before calling it (Track A, fuzzed). Triangle indices and NaN positions in build input are rejected.

**Memory.** Recast and Detour allocators are routed to `host->mem_alloc` with `rcAllocSetCustom` / `dtAllocSetCustom`. Asserts are compiled out; no libstdc++ dependency; checked by `scripts/check_unloadable.sh`.

**Hot-swap.** State chunks: `NVWD` (worlds, filters, links), `NVTL` (dynamic tiles and the list of asset tiles as asset id + coordinate), `NVAG` (agents, follow state, paths). The binding re-registers assets before commit (ARCHITECTURE §3 step 4). A build in flight defers the swap (`SystemHandle.BeginWork`/`EndWork`).

*Known gap (2026-12-12):* the plugin writes `NVWD` and `NVAG` only. Tiles built at run time are not saved (`NVTL` is not written), and neither is the Detour crowd's state: corridors, local boundaries and sliced path queries in flight inside `dtCrowd`. After a swap the host builds the navmesh again and the agents plan again, so they resume close to where they were (`tests/swap_state.cpp` allows 1 m), not bit-exact. The CLI swaptest (`scenarios_nav.c`) therefore fails with MISMATCH. A bit-exact swap needs `NVTL` save and load with every tile validated, plus saving and restoring the crowd, which means changing the vendored Recast/Detour.

---

## 5. Unity binding (`com.twest.ages.nav`)

Depends on `com.twest.ages` and `com.twest.ages.editor`. Does **not** depend on `com.unity.ai.navigation`.

**Assets** (`Assets/Create/AGES/Navigation/…`):

| Asset | Content |
|---|---|
| `NavAgentType` | radius, height, max climb, max slope, cell size, cell height, tile size, region and contour settings |
| `NavAreaTable` | up to 64 named areas with colour, default cost and entry cost |
| `NavQueryFilter` | include/exclude areas and per-area cost overrides |
| `NavAvoidanceProfile` | `ages_nav_avoid_params` with presets (indoor, outdoor, vehicle-like) |
| `NavData` | cooked tile blob + the settings hash it was built with |

**Components** (`Component/AGES/Navigation/…`): `NavWorld`, `NavSurface` (collects meshes, terrains and colliders in a volume, bakes into `NavData`), `NavArea` (box or convex volume that paints an area), `NavLink`, `NavAgent` (move to a point or Transform; apply mode: Transform, CharacterController, Rigidbody, none), `NavInvoker`, `NavObstacle` (marks tiles dirty when it moves).

**Runtime.** `NavWorld` registers `NavData` bytes from a pinned `NativeArray`, gathers agent states into one array, calls `update_begin`, schedules `update_range` as an `IJobParallelFor`, completes it in `LateUpdate`, applies outputs and raises C# events. Geometry collection is main-thread; building is jobs.

**Bridges** (optional assemblies behind `versionDefines`): `AgesNav.Stream` adds and removes `NavData` tiles when a `stream` cell activates or unloads; `AgesNav.Move` feeds desired velocity into `ages_move` as `AGES_MOVE_INPUT_VELOCITY` and runs link traversals as layered moves.

### 5.1 Editor tools (follow `docs/EDITOR-UX.md`)

| Piece | Where | Content |
|---|---|---|
| **Navigation** window (`AgesWindow`) | `Window/AGES/Navigation/Navigation` | Tabs: Agent types, Areas, Bake (surfaces in open scenes with stale state, Bake / Clear, cancellable `Progress`), Convert (finds AI Navigation components and creates AGES equivalents, undoable) |
| **Nav Debugger** (`AgesWindow`) | `Window/AGES/Navigation/Debugger` | Searchable agent list (follows selection), follow status and result, path and corridor, avoidance forces, tile table, timings `PlotView`, `LogView`, `NativeLibraryStatus` |
| Inspectors (`AgesInspector`) | all assets and components | Cook status on `NavData`; issue list |
| Scene view | overlay + gizmos | Navmesh by area colour, tile bounds and state, links with draggable endpoints (`EditorTool`, undo per drag), area volume handles, agent path, corridor and velocity arrows |
| Menus | `GameObject/AGES/Navigation/…` | World, Surface, Link, Area Volume, Agent |

**Validation, each with a fix:** no `NavWorld` in the scene; `NavData` stale against geometry or agent type (Bake); cell size larger than radius/2 (set to radius/3); link endpoint farther than the snap distance from the mesh (Snap); agent type of an agent differs from its world (Assign); area table has unused or duplicate names.

---

## 6. Dependencies on systems on `main`

| System | Use | How |
|---|---|---|
| `ages_core`, loader, `ages_host_cli`, `gen_bindings.py` | everything | build and runtime |
| `com.twest.ages`, `com.twest.ages.editor` | binding, editor kit | package dependency |
| `stream` | tile streaming | host bridge (§5); the libraries never link |
| `move` | movement of characters | host bridge (§5) |
| `hsm`, `sobj` | none required | gameplay code may call `NavAgent` from a task |

Future: `crowd` (row 26) depends on `nav`.

---

## 7. Tests and validator

**Native ctests** (`native/systems/nav/tests`, names `ages_nav_*`):

| Test | Checks |
|---|---|
| `core_build` | flat plane, ramp over max slope, step over max climb, wall: expected polygons and reachability |
| `core_query` | path around a wall, partial path when unreachable, ray hit, project point, area cost changes the route |
| `core_asset_fuzz` | truncated and mutated tile blobs and state never crash |
| `core_state` | save, load, save is byte-identical; handles and paths survive |
| `core_space` | the same scene in right-handed Z-up host units (cm) gives the same paths |
| `core_split` | `update_range` as one range, many ranges and reversed order give identical outputs |
| `steer_follow` | arrival radius, block detection, off-path repath, link pause and resume |
| `steer_avoid` | head-on pair passes without overlap beyond 10 % of radius; 100 agents cross a circle without a persistent jam; wall edges are respected |
| `steer_corridor` | corridor stays on the mesh and narrows at a doorway |
| `contract_check` | header sizes, table size, null and stale-handle behaviour |

Plus the CLI scenario `scenarios_nav.c` (build, 64 agents, swap every 120 frames, compare state with an uninterrupted run) and `scripts/check_unloadable.sh`.

**Unity batch validator** `Ages.Nav.Editor.NavValidation.Run`, printing `AGES-PASS`/`AGES-FAIL` per item: `bindings.layout`, `bake.plane`, `agent.arrives`, `agent.avoids`, `link.traverse`, `stream.tiles`, `swap.playmode`, `editor.audit`, `editor.windows`, `editor.undo`, `player.build`.

---

## 8. Licences and risks

**Licences.** `epic/` and any `EpicDerived/` folder: UE EULA, derived header, Epic notices kept. `third_party/recastnavigation`: zlib, unmodified, record tag and commit in `docs/SOURCES.md`. Everything else MIT. The `.tps` files under every ported folder must be listed (SCOPE-ALL §2.2); none was found in the rows read here.

**Risks**

| Risk | Mitigation |
|---|---|
| Overlap with AI Navigation: users ask "why another navmesh" | Lead with streaming, links, following and avoidance; offer conversion; do not claim to replace it |
| Unverified UE file map | Fetch first; if a file is not as described, write our own and move the code out of `epic/` |
| Recast voxel build cost for large scenes in the editor | Tiled jobs, `Progress`, bake only stale tiles |
| Detour tile loading is a memory-safety hole for untrusted blobs | Validator + fuzzing before M1 is done |
| `dtPolyRef` salt exhaustion with heavy tile churn | Build with `DT_POLYREF64` |
| Avoidance overlap with `crowd` | Code lives in `nav/epic`; if `crowd` needs it, its lead moves it to `native/epic/` |
