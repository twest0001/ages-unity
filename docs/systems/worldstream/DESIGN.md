# World streaming: design (`stream`)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

**Awesome Game Engine Systems (AGES), system #6.** Grid-based automatic world streaming: the world is cut into cells on one or more grids, streaming sources (cameras, players) pull cells in by range and priority, layer sets switch groups of cells on and off at runtime, and hierarchical LOD proxies stand in for cells that are not visible.

- **Library:** `ages_stream` (system name `stream`). Contract: `native/systems/stream/include/ages/ages_stream.h`.
- **Unity package:** `com.twest.ages.stream`, C# namespace `Ages.Stream`.
- **Ported from:** Unreal Engine **5.9.0**, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`. Only the engine-neutral policy maths is ported (§2), into `native/systems/stream/epic/` under the UE EULA (ARCHITECTURE §1a).

Names: in AGES this is "world streaming", "layers" and "layer sets", "proxies" and "proxy layers". Epic's product terms for these features appear in this document only inside UE file paths, and never in code, package, class or UI names.

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Split | The library **decides** (wanted state per cell, priorities, budgets, proxy switching) and emits commands. The engine **loads** (async scenes, activation) and reports cell states back. The library never touches content. |
| Port vs own | Port UE 5.9's policy maths: source shapes and sectors, grid levels, cell placement, the static R-tree with sphere and cone tests, cell priority and sort order, streaming-performance classes, layer state resolution, source velocity, reference clusters, proxy visibility and warmup. Our own code: the ABI glue, the world/frame state machine, budgets as counts, the state blob, hysteresis, and all of the Unity side. |
| Grids | Two kinds, as in UE 5.9: **square** (fixed power-of-two levels over the generated bounds) and **loose** (unbounded hierarchical, 2D columns or 3D cubes). Up to 64 grids per world. One R-tree per grid serves both at runtime. |
| Cell identity | A cell = (grid, level, coords, layer set). Each cell has a 64-bit **key** hashed from names and ints, stable across re-cooks. Hot-swap and debugging use keys. |
| Layers | States Unloaded < Loaded < Activated, with parent capping, ANY/AND logic over multi-layer cells and a priority bonus. These follow UE's rules. |
| Proxies | Proxy cells live in proxy grids (coarser cells, longer range). A proxy shows iff its proxy cell is active and its source cell is not visible, with an N-frame warmup before a source cell hides. Proxies are hierarchical: a proxy's source can itself be a proxy cell. **Proxy meshes are baked engine-side.** |
| Hysteresis | UE has none. AGES adds `unload_range_scale` (default 1.0, which matches UE) and `min_resident_frames`. These are our own code, flagged as additions. |
| Budgets | Counts in the library (UE's 4 loads in flight, plus activation, deactivation and unload caps). A milliseconds budget is enforced in the engine's command executor. |
| Threading | MAIN `update_begin` builds the candidate cells with R-tree queries. RANGE `update_range` does the exact tests and priorities per candidate, writing only its own slots. MAIN `update_end` resolves, sorts, budgets and emits. The result is deterministic: candidates are in cell order and ties break on cell index. |
| Hot-swap | The state blob holds worlds, per-cell runtime state by key, layer states, source velocity history, proxy states and the handle pool. Layouts are host assets, re-registered under the same id. After a swap the binding re-reports every non-unloaded cell. |
| Unity | Cells are **additive scenes** (default) or **Addressables scenes**. Each cell scene has one root object saved inactive: Loaded = scene loaded with its root inactive, Activated = root active. Never use `allowSceneActivation = false`. Sources come from `StreamingSource` components on cameras and players, with Camera.main as the fallback. A scene splitter, proxy baker, cell view and debugger are provided. |
| `pagepool` | Not used. ARCHITECTURE §8 lists world streaming in the `pagepool` family, but the cell policy shares little with page residency, and `pagepool` doesn't exist yet. Sharing the budget code can be revisited when it lands. |

## 1. What UE does, in one page

UE 5.9's runtime streaming has four parts that matter here:

1. **Streaming sources.** Each frame, providers (player controllers, plus custom ones) give a list of sources.
   - A source has a location, rotation, target state (Loaded or Activated), priority (0 = highest, 128 = normal, 255 = lowest), a block-on-slow flag, include/exclude target grids, and **shapes**.
   - A shape is a sphere, or a spherical sector with a local offset and rotation. Its radius is either explicit or a scale of the grid's loading range.
   - The subsystem derives velocity with a moving average. It resets velocity on teleports over 100 m and on gaps over 5 s.
   - A quantized hash (4 m location, 10° rotation) detects "nothing changed" frames.
2. **The runtime hash.** Cells and grids, queried with the sources' shapes.
   - The classic hash uses fixed square levels per grid.
   - 5.9's hash set uses runtime partitions (the loose hierarchical grid) with a static R-tree over cell bounds, and sphere and cone queries.
   - Every cell gets a wanted state (load or activate), and source info folded into a **sort priority**: source priority, then hierarchy level (coarse first), then cell priority, then a spatial term from distance ratio × angle to the source's facing or velocity.
3. **The streaming policy.**
   - Builds to-activate, to-load and to-unload sets against the current cells. Activation supersedes loading; anything not wanted is unloaded.
   - Sorts across worlds, then applies a load budget of 4 cells in flight (always-loaded cells are exempt, and there is no limit while blocking).
   - Classifies **streaming performance** (Good/Slow/Critical/Immediate) from how close sources are to cells that are not yet visible. It blocks on loading when a blocking source is critically close to a block-on-slow cell.
4. **Layers and proxies.**
   - Layer runtime states are capped by parents and combined per cell (ANY by default, ALL optionally); a layer priority adds to the cell priority.
   - Proxy cells stream like normal cells on a coarser partition. The proxy runtime subsystem shows a proxy while its source cell is not visible, with a warmup of N frames (default 5).

The rest is engine binding: levels and actors, the level-streaming objects, replication and server streaming, editor actor descriptors, cooking. It has nothing to port; the Unity side replaces it (§10).

## 2. Port map

UE paths are relative to `Engine/Source/Runtime/Engine/` unless they start with `Core/`. **Port** means a renamed, restyled copy in `native/systems/stream/epic/`, with the §1a header and Epic's notice kept. **Adapt** means ported logic behind our own data structures, still in `epic/`. **Own** means our code outside `epic/`. **Engine** means the Unity side (our code).

| UE source (5.9.0) | What it holds | Treatment | AGES file |
|---|---|---|---|
| `Public/WorldPartition/WorldPartitionStreamingSource.h`, `Private/WorldPartition/WorldPartitionStreamingSource.cpp` | Source and shape structs, spherical sector, `IntersectsBox`, shape iteration, quantized change hash | **Port** the sector maths and shape→sector conversion; **adapt** the hash to our source struct; drop replay/remote flags | `epic/stream_shapes.hpp/.cpp` |
| `Core/Public/Math/StaticSpatialIndex.h` | Static R-tree (and list) with box, sphere and cone (`FastConeAABBIntersection`) queries | **Port** the R-tree build and the sphere and cone queries onto `ages_core` containers | `epic/static_rtree.hpp` |
| `Public/.../RuntimeSpatialHash/RuntimeSpatialHashGridHelper.h`, `Private/.../RuntimeSpatialHashGridHelper.cpp` | Square grid levels, cell coords, intersecting-cell iteration, placement of bounds into a level | **Port** | `epic/grid_square.hpp/.cpp` |
| `Public/.../RuntimeHashSet/RuntimePartitionLHGrid.h`, `Private/.../RuntimePartitionLHGrid.cpp` | Loose hierarchical grid: level from size, coords from centre, 2D/3D, proxy partition at 2× cell size | **Port** | `epic/grid_loose.hpp/.cpp` |
| `Private/WorldPartition/WorldPartitionRuntimeCellData.cpp`, `...RuntimeCellDataSpatialHash.cpp`, `RuntimeHashSet/WorldPartitionRuntimeCellDataHashSet.cpp`, `Public/.../WorldPartitionRuntimeCellData.h` | Per-epoch source info: min source priority, distance ratio × angle ratio, min distances, slow-streaming ratios; `SortCompare` (base and spatial-hash variants) | **Port** (base and spatial-hash sort as two modes, base by default) | `epic/cell_priority.hpp/.cpp` |
| `Private/WorldPartition/WorldPartitionRuntimeHash.cpp`, `...RuntimeSpatialHash.cpp` (`GetStreamingPerformance*`, `GetLoadingRange`, `ResolveDataLayerRuntimeState`) | Performance classes and their constants (0.25 / ×2), loading range per grid, per-cell layer resolution entry | **Port** | `epic/stream_perf.hpp/.cpp`, `epic/layer_state.hpp/.cpp` |
| `Private/WorldPartition/DataLayer/WorldDataLayers.cpp`, `.../DataLayerManager.cpp` | Effective state = min(own, parents); recursive propagation; ANY/ALL checks | **Adapt** to flat layer arrays and an epoch counter | `epic/layer_state.hpp/.cpp` |
| `Private/WorldPartition/WorldPartitionStreamingPolicy.cpp` (`UpdateStreamingStateInternal` and helpers) | Wanted sets → to-activate/load/unload; activation supersedes loading; skip-if-unchanged; low-perf skip | **Adapt** into a pure function over cell arrays (no level objects, no server paths) | `epic/stream_policy.hpp/.cpp` |
| `Private/WorldPartition/WorldPartitionSubsystem.cpp` (source gathering, velocity, cross-world sort, load budget) | Velocity moving average and resets; sort with `SortCompare`; max loading cells (4) minus in-flight; blocking lifts the limit | **Port** velocity; **adapt** the budget loop | `epic/stream_velocity.hpp/.cpp`, `epic/stream_policy.cpp` |
| `Private/WorldPartition/HLOD/HLODRuntimeSubsystem.cpp` | Proxy shown iff source cell not visible; warmup N frames (default 5); skipped while blocking | **Adapt** to proxy index arrays | `epic/proxy_visibility.hpp/.cpp` |
| `Private/ReferenceCluster.cpp` | Connected components over actor references | **Port**, made deterministic (union-find in index order, not hash order) | `epic/gen_clusters.hpp/.cpp` |
| `Private/.../RuntimeSpatialHash/...StreamingGeneration` paths in `WorldPartitionRuntimeSpatialHash.cpp`, `Private/.../RuntimeHashSet/WorldPartitionRuntimeHashSetStreamingGeneration.cpp`, `...HashSetHLODGeneration.cpp` | Cluster placement into grid levels, split per layer set, cell flags and bounds modes; proxy cells per source cell and proxy layer, hierarchical levels | **Adapt** (inputs become flat object records) | `epic/gen_cells.hpp/.cpp`, `epic/gen_proxies.hpp/.cpp` |
| Level streaming cells (`WorldPartitionRuntimeLevelStreamingCell.cpp`), level/actor containers, replication, server streaming, client-only/server-only layers, external objects, level instances, content bundles, editor modules (`Editor/WorldPartitionEditor`), proxy builders | Engine binding | **Engine** (Unity loaders, splitter, baker) or **skip** | `Packages/com.twest.ages.stream/**` |

**Adaptation rules for `epic/` code.**
- No UObject, reflection, `FName`, `TArray` or engine types; use `ages_core` containers on the host allocator.
- UE's Z-up "2D" means the ground plane: project with `ages_space` (§5.1).
- Centimetre constants become metres × `1/meters_per_unit`. Degrees become radians.
- Hash-map iteration becomes index order.
- `double` positions become `float`; grid coords stay integer.
- Identifiers are renamed to our style (`ages::stream::…`).

## 3. Library layout

```
native/systems/stream/
  include/ages/ages_stream.h        contract (port ours)
  CMakeLists.txt                    ages_add_system(stream ...), sources by glob
  src/                              our own code (no Epic-derived lines)
    plugin.cpp                      descriptor, function table, query keys
    world.hpp/.cpp                  world objects, handle pool, config
    layout.hpp/.cpp                 cooked layout format, cook, validate, register
    update.cpp                      update_begin / update_range / update_end glue
    state.cpp                       state_save / state_load / debug_snapshot
    gen.hpp                         internal contract runtime <-> generation (ours)
    gen.cpp, gen_*.cpp              generate(): validation, clustering, placement, proxies, output (WS-B)
    space.hpp                       ground-plane projection from ages_space
  epic/                             ported/adapted UE 5.9 code (EULA only, §2 table)
  tests/                            ctest: unit, property, determinism, fuzz smoke
  tests/swap/                       loader test: hot swap to an incompatible state format is refused
native/hosts/cli/scenarios_stream.c simulated host: path, latency, swap mid-run
```

Capabilities: `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC | AGES_CAP_DEBUG_SNAPSHOT`.

`query` keys:

| Key | Value |
|---|---|
| `max_worlds` | 64 |
| `max_grids` | 64 (a source's `grid_mask` is 64 bits) |
| `max_sources` | 64 per update |
| `max_shapes` | 256 per update |
| `max_layers` | 65535 |
| `max_cells` | 2^24 |
| `layout_version` | the cooked layout version |

## 4. Data model

### 4.1 Cooked layout (asset, read-only at runtime)

The editor builds a layout with `generate` (§9) or from its own data, then `layout_cook` writes it as a blob: magic `AGSL`, version, then the arrays below, with a 64-bit content hash. At runtime `layout_register(asset_id, blob)` validates and copies it. Every index is checked, so the blob is untrusted input.

| Array | Element | Notes |
|---|---|---|
| grids | `ages_stream_grid_desc` (40 B) | kind, cell size, loading range, origin, priority, flags (3D, block-on-slow, height culling, proxy grid, unaligned levels), `proxy_source_grid` |
| layers | `ages_stream_layer_desc` (16 B) | name id, parent, initial state, priority |
| layer_indices | `uint32_t` | Flat lists referenced by cells. A cell's list is its **layer set** (sorted and unique, checked at cook). |
| cells | `ages_stream_cell_desc` (104 B) | key, host payload, streaming bounds, content bounds, grid, level, coords, layer set, priority, flags (always-loaded, spatial, block-on-slow, proxy, 2D) |
| proxies | `ages_stream_proxy_desc` (24 B) | host payload, proxy cell, source cell, proxy layer |

At register time the library also builds:
- one static R-tree per grid over the spatial cells' streaming bounds, in ground-plane 2D for 2D cells and 3D for 3D cells;
- the per-source-cell proxy lists;
- the per-layer cell lists.

These are derived data, never saved.

### 4.2 Runtime state (per world, saved on hot-swap)

| Per | Fields |
|---|---|
| World | handle id, layout asset id, layout hash, config, frame, last query hash, layer epoch |
| Cell | `current` (last reported), `wanted`, `pending_op` and the frame it was issued, `state_frame` (frame current last changed, for `min_resident_frames`), `retry_frame`, `warmup` countdown, flags |
| Layer | requested state, effective state (derived; recomputed on load) |
| Proxy | shown / warming / hidden, warmup countdown |
| Source history (by host `id`) | last position, velocity, last time. Entries not seen for `velocity_reset_time` are dropped. |

**Per-frame scratch (not saved):** the candidate list, per-candidate results (wanted-by-range, keep-by-hysteresis, sort key, min distance, slow ratio, blocking), and the copied sources and shapes.

### 4.3 Sources and shapes (per frame, from the engine)

`ages_stream_source` (80 B) and `ages_stream_shape` (48 B) mirror UE's source and shape fields (§1), with these differences:
- the facing is `rotation * ages_space.forward`;
- the sector angle is in radians;
- `grid_mask` replaces target-grid names (bit i = grid i);
- `extra_radius` is a prediction margin;
- velocity is either derived (UE behaviour) or given by the host (`SRC_HOST_VELOCITY`).

A source with no shapes uses one sphere of each grid's loading range.

## 5. Algorithms

### 5.1 Ground plane and units

- `ages_space.right`, `forward` and `up` must each be a signed basis axis; `world_create` checks this.
  - Ground coordinates are `(u, v) = (p·right, p·forward)`; height is `h = p·up`.
  - For Unity, `u = x`, `v = z`, `h = y`. A Z-up host gets UE's original XY plane.
  - Boxes stay host-space AABBs, and projecting them is a component pick, so this is exact.
- Unit-bearing defaults in the config are in metres (`*_m`) and converted with `meters_per_unit`. Grid sizes and ranges are in host units, as authored.

### 5.2 Grids

**Square** (ported `grid_square`):
- The grid size is the next power of two ≥ 2·ceil(max extent / cell size) over the generation bounds, and there are log2(size) + 1 levels. Each level doubles the cell size, and the top level is one cell.
- Coordinates are `floor((p − origin)/cell + size/2)`.
- `GRID_UNALIGNED` offsets the levels by half a cell (size + 1, except at the top level).
- Placement: the lowest level whose cell contains the bounds entirely (exactly one intersecting cell). `OBJ_BY_LOCATION` places at level 0 by centre.

**Loose** (ported `grid_loose`):
- `level = ceil(log2(maxLen / cell))`, dropped one level when the overhang is under cell/4. Coordinates are `floor((centre − origin) / (cell << level))`.
- Unbounded. 2D cells span infinite height unless `GRID_3D` is set.

**Proxy grids** are grids with `GRID_PROXY`. The splitter defaults them to 2× the source grid's cell size and 2× its range, as UE does; they are authored like any other grid.

### 5.3 Query (begin → range)

`update_begin` (MAIN):
1. Copy the sources and shapes, validate them, and update velocity history: a new id, `SRC_TELEPORTED`, a jump over `teleport_distance_m`, or a gap over `velocity_reset_time` resets it. Otherwise the ported weighted moving average applies.
2. Compute the **query hash**: quantized position and rotation per source, plus target, priority, flags, mask, shapes, the layer epoch and the config epoch. If `CFG_SKIP_UNCHANGED` is set, the hash equals last frame's and `FRAME_FORCE_UPDATE` is not set, then `*out_job_count = 0` and the previous wanted set is kept. Reports alone never force a query: the wanted set doesn't depend on them.
3. For each source × included grid × shape, run a **sphere** query on that grid's R-tree with radius × `max(1, unload_range_scale)` + `extra_radius`. Mark the hits with a frame stamp, then also add every cell that is currently loaded or pending, so unloads are found. Sort the candidate list by cell index. `*out_job_count` = the number of candidates.

`update_range` (RANGE) runs for each candidate in `[begin, end)` against every source, in source order:
- exact shape test (circle/sphere against the box, then the sector `IntersectsBox` for sectors);
- `FORCE_2D` handling, and height culling against content bounds where the grid asks for it;
- **wanted-by-range** = Activated if any hitting source targets Activated, else Loaded if any hits;
- **keep** = hit at the scaled range (hysteresis);
- priority terms (§5.4), the min distance, and the slow ratio and blocking flag (§5.8).

It writes only that candidate's slot. Always-loaded cells skip the query and are wanted at Activated.

### 5.4 Priority and sort order (ported)

Per cell, over the sources that hit it:
- `source_priority` = the minimum source priority.
- The spatial term is UE's `distRatio × angleRatio`, minimised over sources:
  - `distRatio = clamp(|c − closest(content)|² / r², 0, 1)`;
  - `angleRatio = cos·0.5 + 0.5`, where cos is between the facing (or the normalized facing + velocity with `SRC_VELOCITY_SORT`) and the cell→source direction (so cells ahead stream first), and is −1 when the source is inside the content.

Commands sort by:
1. `source_priority` ascending;
2. hierarchy **level descending** (coarse cells first);
3. `cell.priority + Σ layer priority` ascending;
4. grid priority ascending;
5. spatial term ascending;
6. **cell index** ascending (our deterministic tie-break).

`command.priority` carries the spatial term. The array order is authoritative.

### 5.5 Layers (ported rules)

- `effective(layer) = min(requested(layer), effective(parent))`. `layers_set_state` bumps the layer epoch, and the effective states are recomputed in `update_begin`.
- A cell's layer state:
  - no layers → Activated;
  - ANY (default) → Activated if any of its layers is Activated, else Loaded if any is Loaded, else Unloaded;
  - ALL (`LAYOUT_LAYER_AND`) → Activated if all are Activated, else Loaded if all are at least Loaded, else Unloaded.
- `wanted = min(wanted-by-range, layer state)`. Always-loaded cells use Activated as their range term.

### 5.6 Policy: wanted → ops

**Per cell, in `update_end`:**
- If `pending_op` is set, do nothing: only one op per cell is in flight, and there is no cancellation (Unity can't cancel a scene load). The cell is reconciled once its report arrives.
- **Hysteresis (AGES addition):**
  - if the range term is Unloaded but `keep` is set and `current ≥ Loaded`, the range term becomes `min(current, source target)`;
  - a cell is not deactivated or unloaded within `min_resident_frames` of its `state_frame`.
- Transitions:

| current | wanted | op |
|---|---|---|
| Unloaded | ≥ Loaded | LOAD (after LOAD completes and wanted is Activated: ACTIVATE) |
| Loaded | Activated | ACTIVATE |
| Activated | Loaded | DEACTIVATE (may wait for proxy warmup, §5.9) |
| ≥ Loaded | Unloaded | UNLOAD (may wait for proxy warmup) |
| FAILED | any | becomes Unloaded; retried after `retry_delay_frames` with `CMD_RETRY` |

**Emission order:**
1. deactivations and unloads (they free memory);
2. activations (UE: activation supersedes loading);
3. loads;
4. proxy ops.

Groups 1–3 are each in sort order (§5.4).

**Budgets:**
- loads: `max_loads_in_flight − pending loads`;
- activations, deactivations and unloads: per-frame caps (0 = unlimited);
- always-loaded cells and `FRAME_BLOCKING` frames are exempt.
- With `FRAME_LOW_PERF`, activations of non-blocking cells are skipped (as in UE).

Ops held back by a budget stay wanted and come out in later frames. If the commands view is full, the rest are counted in `deferred_count` and not lost.

### 5.7 Reports

The engine reports **every** change, including ones it was not asked for. On a matching report the library clears `pending_op` and sets `current` and `state_frame`.
- A report that contradicts the pending op (for example Unloaded while LOAD is pending) is taken as the truth, with a debug log.
- FAILED clears the pending op and arms the retry.
- Reports between `update_begin` and `update_end` are an `AGES_ERR_STATE` error.

### 5.8 Streaming performance and blocking (ported)

- Only spatial cells that are wanted but not yet visible count (wanted Activated and not Activated, or wanted Loaded and Unloaded).
- `ratio = (distance − half cell size) / loading_range`. Then:
  - ≤ 0 → Immediate;
  - < `slow_ratio` → Critical;
  - < `slow_ratio × slow_warning_factor` → Slow;
  - else Good.
- The worst class goes in `performance`, and the lowest ratio in `slow_ratio`.
- **Blocking:**
  - When the cell has `BLOCK_ON_SLOW`, the requesting source has `SRC_BLOCK_ON_SLOW`, the ratio is below `block_ratio` and `CFG_BLOCK_ON_SLOW` is on, the cell's commands get `CMD_BLOCKING` and the result gets `RESULT_BLOCK`.
  - The engine then decides: raise loading priority, show a loading screen, or wait. It sets `FRAME_BLOCKING` while it waits, which lifts the budgets.

### 5.9 Proxies (adapted from the proxy runtime subsystem)

- A proxy's target visibility is `CFG_PROXIES && proxy_cell.current == Activated && source_cell.current != Activated && the proxy's layer set allows it`. A proxy cell inherits its source cell's layer set (§9).
- **Proxy cell activated:** its proxies start hidden. Those that should be visible get `PROXY_WARMUP`, then `PROXY_SHOW` after `proxy_warmup_frames`.
- **Source cell about to hide** (DEACTIVATE or UNLOAD with a visible-capable but hidden proxy): emit `PROXY_WARMUP` for its proxies and hold the cell's op for `proxy_warmup_frames`. Then emit `PROXY_SHOW` and the op in the **same** frame, so nothing pops.
- **Source cell reported Activated:** `PROXY_HIDE` for its proxies in the next `update_end`. There can be one frame of overlap, but never a hole.
- **Hierarchical proxies:** the same rules apply when the source cell is itself a proxy cell.
- Warmup is skipped while `FRAME_BLOCKING` is set and when `proxy_warmup_frames = 0`.

### 5.10 Determinism

- Iteration is always in index order: candidates are sorted, sources are walked in input order, and ties break on cell index.
- Maths is single-precision with `-ffp-contract=off`, using `ages_core`'s maths wrappers.
- The same layout, report stream and source stream give a bit-identical command stream on Linux and Windows builds, which is what `AGES_CAP_DETERMINISTIC` promises. The CLI scenario checks it (§12).

## 6. C ABI

The header is the full contract: `native/systems/stream/include/ages/ages_stream.h`. Function table `ages_stream_api` (17 functions, 144 B):

| Function | Kind | Purpose |
|---|---|---|
| `config_default` | READ | Fill defaults (table in the header comments) |
| `generate` | MAIN, offline | Objects + references + grids + layers + proxy layers → cells, object→cell, clusters, proxies (§9). Two-call sizing via `AGES_ERR_BUFFER_TOO_SMALL`. |
| `layout_cook` | MAIN, offline | Validate a layout desc and write the cooked blob to an `ages_writer` |
| `layout_register` / `layout_unregister` | MAIN | Add/remove a cooked layout under a host-chosen asset id (copied) |
| `world_create` / `world_destroy` / `world_set_config` | MAIN | World lifetime. Handles are `{id}` with a generation. |
| `world_get_info` | READ | Counts, layout hash, frame, `max_commands` |
| `layers_set_state` / `layers_get_state` | MAIN / READ | Layer runtime states |
| `cells_report` | MAIN | Engine → library: cell states after executing commands |
| `update_begin` | MAIN | Sources and shapes in; returns the RANGE job count |
| `update_range` | RANGE | Exact tests + priorities over candidates `[begin, end)` |
| `update_end` | MAIN | Policy, budgets, proxies → sorted commands + frame result |
| `cells_read` | READ | Per-cell runtime info for debuggers and gizmos |
| `debug_snapshot` | READ | Binary snapshot (§8) |

**Rules followed** (ARCHITECTURE §2):
- the layout rule, with `AGES_ASSERT_SIZE` on every struct (checked with `-Wpadded` on gcc, clang and MinGW);
- extensible structs start with `size, version`, and hot-path arrays (sources, shapes, reports, commands) are versioned by the API minor;
- handles carry a generation, and a stale handle returns `AGES_ERR_INVALID_HANDLE`;
- errors go to the host log;
- every blob is untrusted (layout, state);
- appends only within API major 1.

**Frame contract:**
- `cells_report` → `layers_set_state` → `update_begin` → `update_range` × N → `update_end`, with no other call on that world in between, except READ calls.
- A host with one thread calls `update_range(0, n, 0)` once.

## 7. Threading

- The library owns no threads and keeps no `thread_local` state.
- `update_range` reads shared data (layout, R-trees, copied sources) and writes only the per-candidate slots in its range, so any partition of `[0, job_count)` over any number of workers gives identical results.
- `generate` may fan out with `host->parallel_for` (placement per cluster, proxy bounds). The result doesn't depend on the worker count.
- **Unity:**
  - `update_range` runs in an `IJobParallelFor` (Burst if spike 0 in the core binding allows function pointers into the table, else a non-Burst job), with a batch size of 64.
  - The job is scheduled and completed inside the streaming PlayerLoop step.
  - The cost is small: about 10k candidates × 8 sources fits in 0.5 ms on one core.

## 8. Hot-swap state

`state_save` writes the standard container (`ages_plugin.h`), with schema `AGES_STREAM_STATE_SCHEMA` = 1:

| Chunk | Flags | Content |
|---|---|---|
| `SHDL` v1 | REQUIRED | World handle pool: slot generations, free list |
| `SWLD` v1 | REQUIRED | Per world: handle id, layout asset id, layout hash, config, frame, last query hash, layer epoch |
| `SCEL` v1 | REQUIRED | Per world: cell count, then per cell `{key u64, current i8, wanted i8, pending_op u8, flags u8, state_frame u32, retry_frame u32, issued_frame u32, warmup u16, pad}` |
| `SLYR` v1 | | Per world: requested layer states |
| `SPRX` v1 | | Per world: per proxy state and warmup countdown |
| `SSRC` v1 | | Per world: source history `{id, last position, velocity, last time}` |

`state_load`:
1. The host has re-registered the layouts under the same asset ids (swap step 4). A missing layout → `AGES_ERR_NOT_FOUND`, and the swap rolls back.
2. Same layout hash → restore by index. A different hash (the layout was re-cooked between swaps) → restore cells **by key**; saved cells whose key is gone are dropped (logged), and new cells start Unloaded.
3. Derived data (R-trees, effective layer states, per-source-cell proxy lists) is rebuilt.
4. Pending ops survive the swap: Unity's async loads keep running, and their reports land in the new context.

**Binding rule:** after every swap (and every domain reload re-attach), the binding calls `cells_report` with its full view of all non-unloaded cells. This resyncs dropped or renumbered cells, and costs one call.

**Debug snapshot** (`debug_snapshot`): the same container, system `stream`, with no state schema guarantee:
- `DCEL` = `ages_stream_cell_runtime[]`;
- `DSRC` = the last sources plus derived velocity;
- `DQRY` = `{candidate_count, hash, skipped}`;
- `DRES` = the last `ages_stream_frame_result`.

## 9. Generation (offline split)

`generate` turns engine-neutral object records into cells. The engine tool supplies the records (§10.3).

1. **Validate** indices and flags. Layer sets are canonicalised (sorted, unique).
2. **Clusters** (ported `ReferenceCluster`): union-find over the references, processed in input order. A cluster's id is its lowest object index, and clusters are numbered by first appearance.
   - Members must share grid, spatial flag and layer set (UE validates this).
   - We resolve conflicts deterministically and **warn** for each: the grid and layer set of the lowest-index member; non-spatial if any member is non-spatial; block-on-slow if any member is.
3. **Placement** per cluster (union bounds):
   - square or loose grid placement (§5.2);
   - non-spatial clusters → the always-loaded cell of (grid, layer set), level `INT32_MAX`.
4. **Cells** = unique (grid, level, coords, layer set). Then:
   - content bounds = the union of the members' bounds;
   - streaming bounds by `bounds_mode` (cell box, content, or cell ∩ content);
   - flags from the members (block-on-slow if any; 2D for square and loose-2D grids);
   - priority = the minimum over the members.
5. **Key** = 64-bit FNV-1a over `(grid name_id, level, coords, sorted layer name_ids)`. A collision is an error (`AGES_ERR_CORRUPT_DATA`, logged). Keys don't depend on object order or float noise.
6. **Proxies** (adapted from the hash set's proxy generation). For each spatial proxy layer L, and each spatial non-proxy cell C with at least one object of layer L:
   - create a proxy `{source C, layer L}`;
   - place it by C's content bounds in L's grid, in a proxy cell that carries C's layer set;
   - then, while L has a parent L′, do the same for each proxy cell PC holding proxies of L: `{source PC, layer L′}` in L′'s grid.
   - Non-spatial proxy layers put their proxies in the proxy grid's always-loaded cell.
7. **Output** is sorted by (grid, level descending, key). `object_cells` and `object_clusters` are indexed by input object, and `payload`s are left 0 for the engine.

Proxy inputs (for the engine baker):
- A level-0 proxy is built from the objects in `source_cell` whose `proxy_layer` matches.
- A higher-level proxy is built from the proxies held by `source_cell` whose layer's parent matches.

## 10. Unity binding (`com.twest.ages.stream`)

The binding is our own code, under the AGES licence. Per EULA §4, the C# over an Epic-derived library is published free and as source. It never reads UE source and never includes `epic/`. It depends on `com.twest.ages` (core binding, loader, generated P/Invoke), on `com.unity.burst`, `collections` and `mathematics`, and optionally on `com.unity.addressables` (`AGES_STREAM_ADDRESSABLES` via asmdef `versionDefines`).

```
Packages/com.twest.ages.stream/
  Runtime/                Ages.Stream.Runtime.asmdef
    Generated/            gen_bindings.py output for ages_stream.h
    Data/                 StreamingLayout, StreamingSettings, StreamLayer (ScriptableObjects)
    Authoring/            StreamUnit, StreamAlwaysLoaded, StreamLayerMember, StreamGridOverride (components)
    StreamingWorld.cs     owns the native world; PlayerLoop step; layer API; events
    StreamingSource.cs    component on cameras/players
    Loading/              ICellLoader, SceneCellLoader, AddressablesCellLoader, CommandExecutor
    Proxies/              StreamProxy component, ProxyRegistry
    Debug/                gizmos, runtime stats overlay
  Editor/                 Ages.Stream.Editor.asmdef
    Splitter/             SceneSplitterWindow, ObjectCollector, ReferenceScanner, CellSceneWriter
    Proxies/              ProxyBakerWindow, MeshMerger
    CellView/             SceneView overlay, StreamingDebuggerWindow (UI Toolkit)
    Validation/           StreamingDemoValidator (batch, AGES-PASS/FAIL)
  Tests/Editor, Tests/Runtime
Assets/AgesSamples/WorldStreaming/   demo generator, flythrough path, layer toggles (Generated/ is git-ignored)
```

### 10.1 Runtime

**`StreamingWorld`** (one per streaming root, in the persistent scene):
- **Setup:** holds the `StreamingLayout` asset (its cooked bytes, cell table, proxy table, layer list), config overrides, the loader mode (Scenes / Addressables) and `executionBudgetMs` (default 2 ms).
- **Lifecycle:** on enable it registers the layout bytes (asset id = the layout's stable hash) and creates the world. It also registers a re-registration callback with the core `HotSwapManager` (swap step 4).
- **Per frame** (a PlayerLoop step after `PreLateUpdate`, so cameras have moved):
  1. drain the loader's completion queue into `cells_report`;
  2. gather sources;
  3. `update_begin`, then schedule and complete the `update_range` job;
  4. `update_end`;
  5. hand the commands to `CommandExecutor`;
  6. publish stats and raise `OnBlockingChanged` when `RESULT_BLOCK` flips.
- **API:** `SetLayerState(StreamLayer, StreamLayerState)`, `GetLayerState`, `IsCellLoaded(key)`, `WaitUntilLoaded(Bounds|position, radius)`, and events (`CellActivated`, `CellUnloaded`, `OnBlockingChanged`).

**`StreamingSource`:**
- **Fields:** target state, priority (enum Highest/High/Normal/Low/Lowest → 0/64/128/192/255), block-on-slow, velocity sorting, include/exclude grids (by name from the layout) and shapes (sphere/sector, radius or range scale, local offset and rotation).
- Put it on cameras and on player prefabs. Sources register in a static list (cleared on domain reload). Ids are derived from instance ids per session and stay stable while the object lives.
- If no source is enabled, the world uses `Camera.main`'s transform as one default source (option on the world). Multiple local players or split-screen just add more sources.

**Cell loading** (`ICellLoader`):
- **Scenes (default):** every cell scene contains exactly one root, `__CellRoot`, saved **inactive**.
  - LOAD = `SceneManager.LoadSceneAsync(path, Additive)` in players, `EditorSceneManager.LoadSceneAsyncInPlayMode(path, Additive)` in the editor (no Build Settings entry needed); on completion the root is still inactive → report Loaded.
  - ACTIVATE = `root.SetActive(true)` → report Activated.
  - DEACTIVATE = `SetActive(false)`.
  - UNLOAD = `UnloadSceneAsync` → report Unloaded.
  - `allowSceneActivation = false` is never used (it stalls Unity's whole async load queue).
  - Players need the cell scenes in Build Settings. The splitter adds them only when "Register in Build Settings" is ticked. That writes `ProjectSettings/EditorBuildSettings.asset`, so tests and validators never tick it.
- **Addressables:** the same root convention, with `Addressables.LoadSceneAsync(address, Additive)` and `UnloadSceneAsync(handle)`. Addresses and groups are written by the splitter.
- Failures (an exception or invalid handle) → report FAILED.

**`CommandExecutor`:**
- Runs commands in the given order within `executionBudgetMs`, measured with a `Stopwatch`.
- Unloads, deactivations and load starts are cheap and always run. Activations and proxy shows wait for the next frame when their expected cost does not fit in what is left of the budget. They stay pending in the library, which is fine. The expected cost is the cell's last measured activation, else a running average of activations (proxy shows keep their own average). At least one runs per frame, so a cell that costs more than the whole budget still activates, alone in its frame. (Checking only the time already spent let a second 1 ms activation start at 1.2 ms, giving 2.45 ms frames.)
- `CMD_BLOCKING` commands ignore the budget.

**Proxies:**
- The baker puts each proxy as an inactive child of its proxy cell's root, with `StreamProxy { int proxyIndex }`. They register in `ProxyRegistry` when their cell loads.
- `PROXY_WARMUP` = `SetActive(true)` with every renderer's `forceRenderingOff = true` (uploads meshes and requests texture mips without drawing). `PROXY_SHOW` = `forceRenderingOff = false`. `PROXY_HIDE` = `SetActive(false)`.

**Hot-swap and domain reload:**
- The world handle and layout id live in a static holder; after a domain reload the binding re-attaches via `ages_loader_find`.
- After a swap or re-attach, the binding sends a full `cells_report` resync (§8).

### 10.2 Data and import pipeline from Unity

| Asset | Content |
|---|---|
| `StreamingSettings` (ScriptableObject, authored) | Grids (name, kind, cell size, loading range, origin, priority, flags), proxy layers (name, grid, parent, spatial, bake mode), default grid, bounds mode, layer logic (ANY/ALL), loader mode, output folder |
| `StreamLayer` (ScriptableObject, authored) | name (→ name id), parent, initial state, priority |
| `StreamingLayout` (ScriptableObject, generated) | Grids, layers (refs), cells `{key, scene path + GUID or address, grid, level, coords, layer set, flags}`, proxies `{proxy cell, source cell, layer}`, cooked bytes, layout hash, split report |

The layout is regenerated by the splitter and never hand-edited. **Payload** = the cell index in this asset for cells, and the proxy index for proxies.

Authoring components:
- **`StreamUnit`:** marks a subtree as one streaming object. Default: each root GameObject is a unit.
- **`StreamAlwaysLoaded`:** makes an object non-spatial.
- **`StreamLayerMember`:** lists `StreamLayer`s.
- **`StreamGridOverride`:** chooses a grid and a proxy layer.

### 10.3 Editor tools

**Scene splitter** (`Tools/AGES/World Streaming/Split Scene…`). Non-destructive: it works on a copy of the source scene.
1. **Collect units:** bounds from renderers, colliders, terrain and LOD groups, in world space. Units with no bounds become non-spatial (managers, lights, global volumes).
2. **References:** walk every component's `SerializedObject` for `ObjectReference` properties that point to scene objects in another unit (this also covers joints, LOD groups, events and custom scripts). Unity can't keep cross-scene references, so referenced units **must** share a cell; clustering guarantees that.
3. **Generate:** build the `generate` input (grids, layers, objects, refs, proxy layers) and call the native library through the core binding (editor-side loader).
4. **Write cells:**
   - create `Cells/<grid>/<key-hex>.unity` per cell, with an inactive `__CellRoot`, and move the units in with `MoveGameObjectToScene` and reparenting;
   - put always-loaded cells with no layers in the persistent scene (which also gets the `StreamingWorld`);
   - optionally register the cells in Build Settings (user option, off in tests), or put them in an Addressables group `AGES Stream Cells`.
5. **Cook:** fill in the payloads, then `layout_cook` → `StreamingLayout`.
6. **Report:** cell count and objects per cell, cluster conflicts (warnings from step 2 of §9), oversized cells (more than N objects or M vertices: activation-spike risk), and references the scan could not see (`GameObject.Find`, singletons). These are documented as user responsibilities.

Re-running the splitter is deterministic: file names come from the cell keys, so unchanged cells produce no diff.

**Proxy baker** (`Tools/AGES/World Streaming/Build Proxies`):
- For each proxy in the layout, gather its inputs (§9), then:
  - **Merge mode (v1):** combine meshes per material with 32-bit indices; drop inputs smaller than a size threshold; strip colliders and scripts.
  - **Simplify mode (later):** needs a mesh simplifier. Vendoring meshoptimizer (MIT) is proposed, pending approval.
- Saves mesh assets under `Proxies/`, and writes the proxy objects (inactive, `StreamProxy`) into the proxy cell scenes. Levels are baked bottom-up.

**Cell view and debugger:**
- A SceneView overlay draws grid cells and levels, coloured by state in play mode (from `cells_read`), by layer set in edit mode.
- A `StreamingDebuggerWindow` (UI Toolkit) shows:
  - a 2D map with the sources, their shapes and ranges;
  - a cell table (key, state, wanted, pending, priority, distance);
  - layer states with toggles;
  - the performance class and blocking state;
  - counts of commands per frame.
- An edit-mode "Open cells in selection" action loads the chosen cell scenes additively for editing.

**Known Unity-side gaps** (documented, not solved in v1):
- Lightmaps and occlusion data are per scene: bake with all cell scenes open (`Lightmapping.BakeMultipleScenes`).
- NavMesh per cell is v2.
- Terrain: use tiles, one unit per tile.

## 11. Unity test sample (`Assets/AgesSamples/WorldStreaming` + validator)

- **`DemoWorldGenerator`** (editor, deterministic seed) builds `Assets/AgesSamples/WorldStreaming/Generated/StreamingDemo_Source.unity` (the folder is git-ignored by its own `.gitignore`):
  - 4 km × 4 km ground of 64 m tiles;
  - ~20k props (primitives with shared materials);
  - 300 "buildings" (a parent with children, plus a `NeighbourLink` script that references another building, to exercise clusters);
  - 50 objects in layer `Event` (initial Unloaded) and 50 in `Night` (initial Activated, parent `Event` for the cap test);
  - one proxy layer.
- **Settings:**
  - main grid: loose 2D, cell 128 m, range 384 m;
  - proxy grid: cell 512 m, range 2 km;
  - config: `unload_range_scale` 1.1, budget 2 ms.
- **Flythrough:** a camera follows a closed path at 30 m/s with a `StreamingSource`. A second, static source targets Loaded.
- **`StreamingDemoValidator.Run`** (batch, `-nographics` is fine since nothing is judged visually; the play-mode test drives a fixed timestep). Each check prints `AGES-PASS` or `AGES-FAIL`:
  1. **split:** more than 100 cells; every unit in exactly one cell; no cross-cell references; a second split gives an identical layout hash;
  2. **coverage:** every cell within 0.75 × range of the camera is Activated within 2 s of entering;
  3. **unload:** cells beyond range × 1.1 + one cell are unloaded within 2 s;
  4. **budget:** executor time ≤ 2 ms on non-blocking frames; loads in flight ≤ 4;
  5. **proxies:** every spatial cell within proxy range is either Activated or has its proxy shown (no holes) after warmup;
  6. **layers:** `Event` → Activated loads its cells and `Night` follows its cap; back to Unloaded unloads them;
  7. **determinism:** two runs give the same command-log hash;
  8. **swap (editor):** a hot-swap mid-flight (same binary via `HotSwap.Request`) causes no extra LOAD/UNLOAD, and the command log after the swap equals the no-swap run.

## 12. Native tests

- **Unit tests for the `epic/` ports:**
  - sector vs box (spheres, ≤ 180° and > 180° sectors);
  - R-tree sphere and cone queries against brute force on random boxes;
  - square and loose level and coord tables;
  - the layer truth table (ANY/ALL × parents);
  - the sort order;
  - performance classes at the boundary values;
  - velocity resets.
- **Generation:**
  - clusters: random graphs against a reference DFS, with deterministic numbering;
  - every object is placed exactly once;
  - keys are stable under object reordering;
  - proxy hierarchy counts.
- **`scenarios_stream.c`** in `ages_host_cli`:
  - a 64 × 64 synthetic world with one proxy level and two layers;
  - a scripted source path plus a fake host with 1–5 frames of load latency and 2% FAILED;
  - invariants checked every frame: one op per cell, budgets, no hole when proxies are on, wanted ⊆ range ∪ hysteresis;
  - a **swap mid-run** (state save → new context → load) must give an identical command stream;
  - Linux vs Windows (when runnable) command-stream hashes must match.
- **Fuzz smoke:** mutated layout and state blobs must never crash and must return `AGES_ERR_CORRUPT_DATA` or `AGES_ERR_VERSION`.
- **Incompatible swap** (`tests/swap/`, through the loader): a stream image that only reads state schema 2 is refused at preflight, and one that claims schema 1 but cannot read it is rolled back at load-state; both return `AGES_ERR_VERSION` with a logged reason, the old image keeps its context, generation and state, and its command stream matches a run without swaps.

## 14. Risks and open questions

1. **Unity activation spikes.** `SetActive(true)` on a large cell runs every `Awake`/`OnEnable` synchronously. Mitigation: the ms budget, the splitter's oversized-cell warning, and guidance on cell sizes. Spreading one activation over several frames needs a sub-cell activation step, which is v2.
2. **Hidden references.** Unity can't keep cross-scene references. Serialized references are clustered, but runtime lookups (`Find`, singletons, `FindObjectsByType`) are invisible to the scan. They are documented, the splitter reports common patterns, and `StreamAlwaysLoaded` is the escape hatch.
3. **Baked data per scene.** Lightmaps, occlusion, NavMesh and reflection probes need multi-scene baking. These are documented gaps in v1.
4. **Burst and function pointers** (core spike 0). If Burst can't call the table, `update_range` runs in a plain job. It costs about 0.5 ms either way.
5. **Float precision in large worlds.** Positions are float32, and there is no origin shifting in v1 (a `world_shift_origin` call can be appended in a minor version). Keys and coords are integer, so the layout stays stable.
6. **Port fidelity.** Sort and performance maths are ported verbatim and tested at the boundaries. The policy is adapted (no level objects), so behaviour differences are possible. WS-A writes down every intentional difference in the file headers and in `docs/SOURCES.md`.
7. **Proxy quality.** Merge-only proxies are heavy. A simplifier needs approval for meshoptimizer (MIT).
8. **Architecture deviations to confirm.** The system header sits at `native/systems/stream/include/ages/ages_stream.h` (ARCHITECTURE §1), not `native/include/ages/`, which is ours and ABI-only. `pagepool` is not used (§0).
9. **EULA.** The `epic/` files carry the §1a header and Epic's notice; the C# package is our own and is published as source. The open EULA points in ARCHITECTURE §10 (who may receive derived source) also decide where `ages_stream` can be published.

## 15. UE files read for this design

All from tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (`Engine/Build/Build.version` 5.9.0), read in a sparse clone outside the repo. No code was copied into this document or into the header: the header's identifiers, layouts and formats are our own.
- `Engine/Source/Runtime/Engine/{Public,Private}/WorldPartition/`:
  - `WorldPartitionStreamingSource.{h,cpp}`, `WorldPartitionRuntimeHash.{h,cpp}`, `WorldPartitionRuntimeSpatialHash.{h,cpp}`;
  - `RuntimeSpatialHash/RuntimeSpatialHashGridHelper.{h,cpp}`;
  - `WorldPartitionRuntimeCellData.{h,cpp}`, `WorldPartitionRuntimeCellDataSpatialHash.cpp`, `RuntimeHashSet/WorldPartitionRuntimeCellDataHashSet.cpp`;
  - `WorldPartitionRuntimeCell.{h,cpp}`, `WorldPartitionStreamingPolicy.cpp`, `WorldPartitionSubsystem.{h,cpp}`, `WorldPartitionRuntimeLevelStreamingCell.cpp`;
  - `RuntimeHashSet/RuntimePartition.h`, `RuntimeHashSet/RuntimePartitionLHGrid.{h,cpp}`, `RuntimeHashSet/WorldPartitionRuntimeHashSet.cpp`, `...HashSetStreamingGeneration.cpp`, `...HashSetHLODGeneration.cpp`;
  - `DataLayer/WorldDataLayers.cpp`, `DataLayer/DataLayerManager.cpp`;
  - `HLOD/HLODRuntimeSubsystem.cpp`, `HLOD/HLODLayer.h`.
- `Engine/Source/Runtime/Engine/{Public,Private}/ReferenceCluster.{h,cpp}`.
- `Engine/Source/Runtime/Core/Public/Math/StaticSpatialIndex.h`.
- `Engine/Source/Editor/WorldPartitionEditor/`: file list only.
