# Procedural generation graph (`pcg`): design

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Part of **Awesome Game Engine Systems** (AGES). System name `pcg`, library `ages_pcg`, Unity package `com.twest.ages.pcg`, namespace `Ages.Pcg`. In UI the system is called **"Procedural Graph"**.

A node graph that samples surfaces, splines, volumes and meshes into **points**, filters and transforms them, and turns them into **spawn batches** (instanced meshes or prefabs). The graph is **deterministic** (same inputs and seeds, same output, whatever the worker count) and **incremental** (it is split into world-anchored cells, results are cached by content, and an edit regenerates only the cells it touches).

This is ARCHITECTURE §8 row 5: **port the data model and nodes from UE 5.9's PCG plugin; the executor, cache, scheduler and engine binding are our own.**

Contract headers (committed, compile-checked with GCC, Clang and MinGW in C11 and C++17):

| Header | Licence | What it holds |
|---|---|---|
| `native/systems/pcg/include/ages/ages_pcg.h` | ours (MIT) | Public C API: handles, source and generator descriptors, execution waves, host queries, events, spawn batches, inspection, `ages_pcg_api` function table |
| `native/systems/pcg/include/ages/ages_pcg_graph.h` | ours (MIT) | The cooked graph blob the editor writes: header, nodes, pins, edges, parameters, grid radii, settings and string sections |
| `native/systems/pcg/epic/include/ages/ages_pcg_nodes.h` | **UE EULA** | Node kinds and per-node settings structs. They mirror UE's node settings (fields, enums, defaults), so the header is derived and lives under `epic/` |

**Why the headers are in `native/systems/pcg/include/ages/` and not `native/include/ages/`.** ARCHITECTURE §1 reserves `native/include/ages/` for the ours shared ABI (`ages_abi.h`, `ages_plugin.h`, `ages_loader.h`) and puts each system's public header in `native/systems/<sys>/include/ages/`. `gen_bindings.py` and `ages_add_system` both look there. The derived nodes header can't sit next to them: §1a allows derived files only under `epic/`.

---

## 1. What Unreal has, and what we do with it

Source: UE 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, `Engine/Plugins/PCG/Source/PCG` (about 218k lines of runtime C++) plus `PCGEditor` (about 60k lines of Slate). Paths below are relative to `Engine/Plugins/PCG/Source/PCG/` unless they say otherwise.

**Port** = translate the logic into `epic/` C++ with our types (no UObject, no reflection, no `F`/`U` names). **Adapt** = keep the behaviour, own design behind the C ABI. **Engine** = lives in the Unity package (or another engine's binding); nothing to port.

| Unreal piece | Where | Decision | Notes |
|---|---|---|---|
| Point data: SoA point array, per-property "single value when all equal" compression, density bounds `(2 - steepness) * bounds`, overlap and Manhattan density | `Public/PCGPointArray.h`, `Public/Data/PCGBasePointData.h`, `Public/Data/PCGPointArrayData.h`, `Private/Data/PCGBasePointData.cpp` | **Port** | Transform becomes our `dtransform` (double); octree becomes a flat grid or sorted-cell index (ours, in `src/`) |
| Spatial data interface: bounds, `SamplePoint`, `ProjectPoint`, `ToPointData`; lazy composites | `Public/Data/PCGSpatialData.h`, `Private/Data/PCGSpatialData.cpp`, `PCGUnionData.cpp`, `PCGIntersectionData.cpp`, `PCGDifferenceData.cpp`, `PCGProjectionData.cpp` | **Port** | Virtual UObject classes become a small C++ vtable per data kind (§12) |
| Spline data and evaluation (Hermite curve, reparam table, interior tests) | `Private/Data/PCGSplineStruct.cpp`, `Private/Data/PCGSplineData.cpp` | **Port** | Host supplies Hermite control points (`ages_pcg_spline_desc`) |
| Landscape data and cache (bilinear heights and normals, tangent frame, layer weights) | `Private/Data/PCGLandscapeData.cpp`, `Private/Grid/PCGLandscapeCache.cpp` | **Port**, as a generic heightfield | Our `HEIGHTFIELD` source kind: a regular grid of heights + optional normals + weight layers. Z-up and centimetres become `ages_space` axes and host units |
| Volume and primitive data | `Private/Data/PCGVolumeData.cpp`, `Private/Data/PCGPrimitiveData.cpp` | **Port** volume (oriented box with steepness); **adapt** primitive to `MESH` | Primitive data needs physics overlap; we use mesh data + host queries instead |
| World data (ray hits against the scene) | `Private/Data/PCGWorldData.cpp`, `Private/Elements/PCGWorldRaycast.cpp` | **Adapt** | Scene queries leave the library as batched host queries (§7.4) |
| Attributes (metadata): entry keys → value keys, parent chains, domains, many types, accessors and selectors | `Public/Metadata/PCGMetadata.h`, `PCGMetadataCommon.h`, `PCGAttributePropertySelector.h`, `Public/Metadata/Accessors/*` | **Port semantics, simplify storage** | Plain typed columns per data object, no parent chains (§4.3). Selector syntax kept (§4.4) |
| Seeds: `ComputeSeed` (1, 2, 3 args), `ComputeSeedFromPosition`, settings seed combination, `FRandomStream` | `Public/Helpers/PCGHelpers.h`, `Private/Helpers/PCGHelpers.cpp`, `Private/PCGSettings.cpp`, `Engine/Source/Runtime/Core/Public/Math/RandomStream.h` | **Port bit-exact** | §6. Position seeds use a host-unit quantum equal to UE's 1 cm |
| Node elements (samplers, filters, transforms, pruning, spawners, attribute ops, control flow) | `Private/Elements/**`, `Private/MeshSelectors/**`, `Private/InstanceDataPackers/**` | **Port** | Node list in `ages_pcg_nodes.h` and §5.3. Settings become plain structs |
| Spatial noise (Perlin, caustic, Voronoi, fBm, edge mask) | `Private/Elements/PCGSpatialNoise.cpp` | **Port** | Self-contained, so FastNoise2 (named in ARCHITECTURE §8) isn't needed for v1 |
| Mesh sampler | `Engine/Plugins/PCGInterops/PCGGeometryScriptInterop/.../Elements/PCGMeshSampler.cpp` | **Port** one-per-triangle and one-per-vertex; **defer** Poisson | Poisson relies on GeometryScript / GeometryProcessing; milestone 3 |
| Self-pruning | `Private/Elements/PCGSelfPruning.cpp` | **Port**, minus collision mode | Collision mode needs physics; `use_collision` is reserved and must be 0 |
| Graph compiler: topological order, subgraph inlining, static culling, grid-size resolution, pin-dependency expressions | `Private/Graph/PCGGraphCompiler.cpp`, `Private/Graph/PCGPinDependencyExpression.cpp` | **Port** the algorithms | Works on our blob instead of `UPCGGraph` |
| Executor (task graph, time slicing, game-thread elements, async loops) | `Private/Graph/PCGGraphExecutor.cpp` | **Own** | Replaced by host-scheduled waves (§7). Dynamic branch culling semantics kept |
| Graph cache (LRU keyed by element + dependency CRC; full content CRC for samplers) | `Private/Graph/PCGGraphCache.cpp` | **Own**, same keying rules | §8 |
| Hierarchical grids (`EPCGHiGenGrid` 4 m … 4096 km), grid linkage | `Public/PCGCommon.h`, `Private/Elements/PCGHiGenGridSize.cpp` | **Port** sizes and rules | Grid sizes stored in metres (`grid_m`). Multi-level graphs are milestone 3 |
| Runtime generation scheduler and priority policy (distance and direction), generation / cleanup radii | `Private/RuntimeGen/PCGRuntimeGenScheduler.cpp`, `Private/RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.cpp` | **Port** policy maths; **own** scheduler | Driven by `ages_pcg_gen_source` |
| PCG component, partition actors, subsystem, actor tracking | `Private/PCGComponent.cpp`, `Private/Grid/*`, `PCGSubsystem` | **Adapt** | Generators, cells and sources in the library (§3); objects and tracking in the binding |
| Static mesh spawner output (ISM/HISM components), actor spawning | `Private/Elements/PCGStaticMeshSpawner.cpp`, `PCGSpawnActor.cpp` | **Port selection logic; engine does the spawning** | Library emits batches; binding renders instances or instantiates prefabs |
| GPU compute graph (`PCGCompute`) | `Engine/Plugins/PCG/Source/PCGCompute` | **Out of scope** | Revisit after milestone 3 |
| Editor: graph editor, attribute list view, debug object tree, profiling, find, diff, visualizers, edit-mode tools | `Engine/Plugins/PCG/Source/PCGEditor` | **Engine** (rewrite) | Unity Graph Toolkit editor and UI Toolkit windows (§13.5). About half the total work |
| Determinism tests | `Private/Tests/Determinism/*` | **Port the test ideas** | Same data, identical data, multiple runs, order independence (§14) |

**Not ported in v1:** the attribute-operation long tail (partition by attribute, sort, reduce, string ops, loops), shape grammar, landscape-specific layer painting tools, PCG data assets, world partition integration, and anything Blueprint. They slot in as new node kinds without ABI changes.

---

## 2. Libraries and folder layout

One shared library, **`ages_pcg`**, built by `ages_add_system(pcg ...)`. It links `ages_core` and nothing else (no libstdc++, no threads, no exceptions, no RTTI; ARCHITECTURE §3 and §6).

```
native/systems/pcg/
  CMakeLists.txt                  ages_add_system(pcg ...) + epic/include on the include path
  include/ages/                   OURS. Public C headers (contracts, ours)
    ages_pcg.h  ages_pcg_graph.h
  src/                            OURS. Everything that isn't a port
    iface/                        internal C++ boundary between src/ and epic/ (§12)
      pcg_iface.hpp  pcg_data.hpp  pcg_node.hpp
    plugin.cpp                    ages_plugin_desc, ages_pcg_api table, argument checks
    assets.cpp  blob_reader.cpp   graph blob validation (untrusted input)
    compile.cpp                   blob -> executable plan, using epic/compile helpers
    world.cpp  sources.cpp        worlds, sources, revisions, dirty boxes
    generators.cpp  cells.cpp     generators, cell tables, requests
    scheduler.cpp                 runtime generation around generation sources
    exec.cpp  tasks.cpp           waves, task states, slices, dynamic culling
    cache.cpp                     result cache (LRU, CRC keys, byte budget)
    queries.cpp                   host query broker
    outputs.cpp                   spawn batches, diffs, events
    inspect.cpp                   inspection snapshots, node stats
    state.cpp                     state_save / state_load chunks
    strings.cpp                   name and string tables
  epic/                           UE EULA ONLY. Ported code
    include/ages/ages_pcg_nodes.h node kinds + settings (contract, ours)
    data/                         point array, attribute columns, selectors, spatial
                                  data kinds (points, spline, heightfield, volume,
                                  mesh, host surface, composites), density maths
    random/                       random stream + seed helpers
    compile/                      subgraph inlining, pin-dependency expressions,
                                  static culling, grid resolution
    nodes/                        one .cpp per node family, registered via §12
    noise/                        spatial noise
    sched/                        distance-and-direction priority policy
  tests/
    runtime/                      OURS: executor, cache, cells, state, swap tests
    nodes/                        EULA: per-node tests, determinism tests (ported ideas)
    graph_builder.hpp             OURS: build blobs in code (tests, CLI scenarios)
```

**Licence boundary.** `src/` never includes `epic/` headers except through `src/iface/` declarations that `epic/` implements, plus `src/compile.cpp`, `src/scheduler.cpp` and `src/plugin.cpp`, which include `epic/include/ages/ages_pcg_nodes.h`, `epic/compile/*.hpp` and `epic/sched/*.hpp` by their `epic/...` path (the `check_unloadable.sh` lint allows a system's own `src/` to include its own `epic/`). The whole `ages_pcg` binary is therefore a derived work and ships under the EULA terms; our own `src/` files stay MIT and reusable.

**Unity package** `Packages/com.twest.ages.pcg/` (§13):

```
package.json  README.md  LICENSE-UnrealEngine-EULA.md
Runtime/            Ages.Pcg.asmdef        OURS: components, sources, driver, spawning
  Generated/        AgesPcg.g.cs AgesPcgGraph.g.cs  (gen_bindings, from our headers)
  EpicDerived/      Ages.Pcg.EpicDerived (part of Runtime asmdef)
    Generated/      AgesPcgNodes.g.cs      (gen_bindings, from the EULA header)
Editor/             Ages.Pcg.Editor.asmdef OURS: GTK graph, importer, cooker, windows
  EpicDerived/Nodes/ GTK node classes generated from ages_pcg_nodes.h (+ hand-written partials)
Plugins/linux/x86_64/  Plugins/windows/x86_64/   ages_pcg binaries (build.sh --install)
Samples~/ProceduralForest/
Tests/Runtime/  Tests/Editor/
```

---

## 3. Concepts

- **World** (`ages_pcg_world`): one per scene. Holds sources, generators, the cache, the task queue and outputs. Created with the host's `ages_space` (axes, handedness, metres per unit).
- **Graph asset**: a cooked blob (`ages_pcg_graph.h`) registered by a host-chosen 64-bit `asset_id`, context-wide, shared by worlds. Host-owned: re-registered after a hot swap.
- **Source**: input data from the scene (heightfield, spline, volume, mesh, point set, parameter set) with tags and a `revision`. The library copies what it needs (§4.1). A graph reads sources through `GET_SOURCES` (by kind and tags) or through its `INPUT` node (the generator's own box).
- **Generator** (`ages_pcg_generator`): a graph instanced over an oriented box with a seed and parameter overrides. Either **unpartitioned** (one cell) or **partitioned** into world-anchored cells of `grid_m` metres. A **runtime** generator creates and removes cells around **generation sources**.
- **Cell**: `ages_pcg_cell_key {x, y, z, grid_m}`; cell (x, y) covers `[x*G, (x+1)*G)` along `space.right` and `[y*G, (y+1)*G)` along `space.forward` (z along `space.up` only for 3D grids). Each cell runs the graph with its `INPUT` = generator box ∩ cell box. World anchoring means seeds and sample positions don't depend on where the generator is or how big it is.
- **Task**: one node in one cell. Tasks run in **waves** scheduled by the host's job system (§7).
- **Spawn batch**: the output of one spawner node, in one cell, for one selected asset: a list of transforms (+ custom floats, + seeds). Batches have deterministic ids, and the library reports them as added, changed or removed (§9).

---

## 4. Data model

### 4.1 Data kinds

Every value on an edge is a **collection** of data items; each item has a kind (`AGES_PCG_DATA_*`), a set of tags and, for spatial kinds, bounds. Data items are **immutable** once their producing task finishes and are reference-counted (counts change only in MAIN calls).

| Kind | Made by | Spatial queries | Notes |
|---|---|---|---|
| `POINT` | samplers, point nodes, `POINTS` sources | `sample_point` via density bounds (UE semantics), `to_points` = itself | §4.2 |
| `SPLINE` | `SPLINE` sources | distance to curve, interior (closed loops), `to_points` via default sampler | Hermite, reparam table |
| `HEIGHTFIELD` | `HEIGHTFIELD` sources | `project_point`/`sample_point` with bilinear height + normal + layer weights | surface |
| `HOST_SURFACE` | `WORLD_RAY_HIT` node | queries go to the host | surface |
| `VOLUME` | `VOLUME` sources, `INPUT` node (generator ∩ cell) | inside test with steepness falloff | oriented box |
| `MESH` | `MESH` sources | surface for mesh sampler; triangle BVH for projection (milestone 2) | |
| `COMPOSITE` | union, intersection, difference, projection | lazy: evaluated per sample, collapsed to points when needed | |
| `PARAM` | `PARAMS` sources, `GET_PARAM`, attribute nodes | none | a one-row attribute table |

`POLYGON2D` and `TEXTURE` are reserved bits for later node families.

**Source copies.** `source_set` copies the kind descriptor's arrays into library memory (heights, splat layers, spline points, mesh buffers), so host views are needed only during the call. The copy is shared by every task that reads it (immutable). Heightfields are stored in tiles of 64×64 samples so a partial edit (with `dirty_hint`) replaces only the touched tiles and keeps per-tile CRCs (§8).

### 4.2 Points

A point data item is an SoA **point array** ported from UE: one column per property, each either a **single value** (all points equal) or a full array. Properties and defaults:

| Property | Type | Default | Selector |
|---|---|---|---|
| transform | `dtransform` (rot, pos, scale) | identity | `$Transform`, `$Position`, `$Rotation`, `$Scale` |
| density | float | 1 | `$Density` |
| bounds min / max | dvec3 | (-1,-1,-1) / (1,1,1) | `$BoundsMin`, `$BoundsMax`, `$Extents`, `$LocalCenter` |
| color | dvec4 | (1,1,1,1) | `$Color` |
| steepness | float | 0.5 | `$Steepness` |
| seed | int32 | 0 | `$Seed` |

Derived read-only selectors as in UE: `$LocalSize`, `$ScaledLocalSize`, `$Index`. Density bounds = `(2 - steepness) * bounds`; density at a sample position falls off per axis inside the density bounds as UE computes it (ported unchanged). The ABI view of one point is `ages_pcg_point` (176 bytes), used by `POINTS` sources, `CREATE_POINTS` and `inspect_points`.

### 4.3 Attributes

UE's metadata (entry keys, value keys, parent chains, many types) is **simplified to typed columns**:

- Each data item has two attribute tables: **elements** (one value per point / vertex / row) and **data** (one value for the whole item). Domain prefixes in selectors pick between them.
- A column is `(name_id, type, single-or-array storage)`, the same compression as point properties. Types: `AGES_PCG_ATTR_*` (f32, f64, i32, i64, vec2, vec3, vec4, quat, transform, bool, name, string, euler, asset).
- Columns are copy-on-write between data items (shared buffer + refcount), which gives the cheap "inherit everything from the input" that UE gets from parent chains, without parent lookups.
- Strings: a per-world interned string table; a `STRING` column stores string ids. `NAME` columns store `ages_name_id` values; `name_register` / `strings_get` map them to text.
- Type broadening follows UE's rules (bool → int32 → int64 → float → double, vec2 → vec3 → vec4, euler ↔ quat), so arithmetic between mixed columns behaves as in UE.

What we lose versus UE: attributes that differ per point *and* were inherited from a parent without copying (UE shares parents; we share whole columns, so a write copies one column). Memory is comparable for the usual workflows.

### 4.4 Selector syntax

Attribute selectors in settings (`*_sel` fields) and in the editor follow UE's text syntax:

```
selector   := [ domain "." ] base { "." extractor }
domain     := "@Data" | "@Elements" | "@Points"             (default: elements)
base       := "$" property | attribute-name | "@Last" | "@Source"
property   := Position | Rotation | Scale | Transform | Density | BoundsMin | BoundsMax
            | Extents | LocalCenter | Color | Steepness | Seed | Index
            | LocalSize | ScaledLocalSize
extractor  := X | Y | Z | W | R | G | B | A | Length | SquaredLength | Normalized | Sum
            | Min | Max | Forward | Right | Up | Pitch | Yaw | Roll | Position | Rotation | Scale
```

- `@Last` = the attribute most recently written on the input (tracked per data item), `@Source` = the input selector of the same node (outputs only).
- `Forward`, `Right`, `Up` extract the rotated `space.forward/right/up` axes, not UE's fixed X/Y/Z. `Pitch`, `Yaw`, `Roll` rotate about right, up and forward respectively.
- Names are case-sensitive; up to 4 extractors deep. `AGES_PCG_NONE` as the string offset = the node's documented default.
- The parser lives in `epic/data/selector.cpp`; errors are `AGES_PCG_DIAG_BAD_SELECTOR` at registration time.

### 4.5 Tags

Data items carry string tags, as in UE: `"Name"` or `"Name:Value"`. Source tags (`ages_pcg_source_desc.tags`, name ids) become data tags. `ADD_TAGS`, `FILTER_BY_TAG` and `GET_SOURCES` work on them. Tags take part in data CRCs.

### 4.6 Units and axes

- **Positions, lengths, extents** in settings, sources and outputs are host units in host axes.
- **Defaults** in `ages_pcg_nodes.h` comments are UE's, in centimetres and Z-up. Editors convert them when they create a node: `value_cm * 0.01 / meters_per_unit`, and "down" becomes `-space.up`.
- **Densities per area** (`points_per_square_meter`) and **grid sizes** (`grid_m`) are in metres, converted inside the library with `meters_per_unit`.
- **2D operations** (surface sampling grid, spatial noise, 2D grids) use the plane spanned by `space.right` and `space.forward`; heights are along `space.up`.
- **Rotations**: euler angles are (pitch about right, yaw about up, roll about forward), in degrees, with the sign of yaw following `space.handedness` so that a positive yaw turns forward toward right in both left- and right-handed hosts.

---

## 5. Graphs

### 5.1 The blob

`ages_pcg_graph.h` defines it: header, nodes (`uid[4]` = the editor's 128-bit node id, kind, settings offset, flags, seed, grid), pins (label, direction, accepted data mask, flags, `override_field` = byte offset into the settings for override pins), edges (output pin → input pin, order significant), graph parameters (name, type, default value), per-grid generation and cleanup radii, then the settings and string sections. The library treats the blob as **untrusted**: every offset, count, kind, enum value and string is checked, and `asset_diagnostics` reports problems per node and pin.

### 5.2 Compile (at `asset_register`)

Ported from UE's graph compiler, working on the blob:

1. Validate structure; reject on corruption (`AGES_ERR_CORRUPT_DATA`).
2. Validate each node: known kind and version, settings size and enum ranges (`validate` callback per kind, §12), pins against the kind's pin table, selectors parsed.
3. Remove reroutes and disabled nodes (disabled nodes pass their first input through, as UE does).
4. **Inline static subgraphs** (`SUBGRAPH` without `DYNAMIC`), offsetting node ids; detect recursion (`AGES_PCG_DIAG_CYCLE`). A missing subgraph asset is `MISSING_SUBGRAPH`, and the graph is recompiled when that asset is registered.
5. Topological sort; cycles are errors.
6. **Grid resolution**: each node gets the grid of its `GRID_SIZE` ancestors (or the generator's default); larger-to-smaller grid order is enforced (`GRID_ORDER`). Milestone 1 compiles single-grid graphs only.
7. **Static culling**: branches whose selection is a constant (`BRANCH`, `SWITCH` without an override pin connected) cull their inactive outputs at compile time.
8. **Pin-dependency expressions** for dynamic culling: per node, the set of upstream output pins that must be active for the node to run.
9. Influence margin: a conservative distance by which an edit can affect neighbouring cells (max of `DISTANCE.maximum_distance`, sampler point extents, `SELF_PRUNING` max extents and similar), used to grow dirty boxes (§8).

Node errors don't fail registration; nodes with errors are culled at run time and reported as `NODE_ERROR` events.

### 5.3 Node set

Kinds and settings: `ages_pcg_nodes.h`. Families: I/O and structure (100s), samplers (200s), spatial operations (300s), point operations (400s), attributes (500s), control flow (600s), spawners (700s). Each kind lists its pins and every field's default.

| Milestone | Kinds |
|---|---|
| **M1** | `INPUT`, `OUTPUT`, `GET_SOURCES`, `GET_PARAM`, `CREATE_POINTS`, `CREATE_POINTS_GRID`, `MERGE`, `REROUTE`, `SURFACE_SAMPLER`, `TRANSFORM_POINTS`, `DENSITY_FILTER`, `SELF_PRUNING`, `SPATIAL_NOISE`, `MESH_SPAWNER`, `DEBUG` |
| **M2** | `SPLINE_SAMPLER`, `VOLUME_SAMPLER`, `MESH_SAMPLER` (triangle, vertex), `PROJECTION`, `DIFFERENCE`, `INTERSECTION`, `UNION`, `WORLD_RAYCAST`, `WORLD_RAY_HIT`, `DENSITY_REMAP`, `BOUNDS_MODIFIER`, `EXTENTS_MODIFIER`, `COPY_POINTS`, `DISTANCE`, `SELECT_POINTS`, `NORMAL_TO_DENSITY`, `GENERATE_SEED`, `MUTATE_SEED`, `ATTRIBUTE_NOISE`, `ATTRIBUTE_FILTER`, `ATTRIBUTE_FILTER_RANGE`, `METADATA_MATHS`, `CREATE_ATTRIBUTE`, `ADD_TAGS`, `FILTER_BY_TAG`, `BRANCH`, `SWITCH`, `PREFAB_SPAWNER`, static `SUBGRAPH` |
| **M3** | `GRID_SIZE` (multi-grid graphs), dynamic `SUBGRAPH`, mesh Poisson sampling, further attribute nodes |

**Overrides.** A pin with `AGES_PCG_PIN_OVERRIDE` targets a settings field by byte offset. At run time the first value of the connected `PARAM` data (or of a graph parameter) replaces that field for this task. That is how graph parameters reach node settings (UE's "override pins"). Overridable fields are scalars, vectors and selectors; the editor exposes them as optional ports.

---

## 6. Determinism and seeds

Ported bit-exact from UE (`PCGHelpers`, `RandomStream.h`, `PCGSettings`):

```
ComputeSeed(a)       = a*196314165 + 907633515                                (uint32 arithmetic)
ComputeSeed(a, b)    = (a*196314165 + 907633515) ^ (b*73148459 + 453816763)
ComputeSeed(a, b, c) = ComputeSeed(a, b) ^ (c*34731343 + 453816743)

RandomStream(seed):  state = uint32(seed)
  next():            state = state*196314165 + 907633515
  frand():           next(); return bitcast<float>(0x3F800000 | (state >> 9)) - 1.0f
  rand_helper(n):    n > 0 ? trunc(frand() * n) : 0
  rand_range(a, b):  a + rand_helper(b - a + 1)
  frand_range(a, b): a + (b - a) * frand()
```

- **Node seed** = `ComputeSeed(node.seed, generator.seed)` when the node uses seeds (UE's `UseSeed`), else UE's default 42. Generator seed default 42. The editor gives each new node a seed (UE seeds a node from a hash of its class name; we use FNV-1a of the kind's name, so it is stable across machines).
- **Per-point** streams: `RandomStream(ComputeSeed(node_seed, point.seed))`, as in UE's transform points and selectors.
- **Surface sampler**: cell indices of the sampling grid are world-anchored (`ceil(min / cell)` .. `floor(max / cell)` in the right/forward plane); each sampling cell uses `RandomStream(ComputeSeed(node_seed, ix, iy))`. So sample positions don't depend on the generator's partition grid or extent, as in UE.
- **Seed from position** = `ComputeSeed(int(p.r / q), int(p.f / q), int(p.u / q))` where `p.r`, `p.f`, `p.u` are the components along `space.right`, `space.forward`, `space.up`, and `q` is `world_desc.seed_quantum` (default: 0.01 m in host units, UE's centimetre truncation).
- **Order independence**: a task's output depends only on its inputs, settings and seed. Slices of one task write separate buffers merged in slice order. Spawn batches and events are emitted in (generator id, cell key, node index, entry index) order. Results are therefore identical for any worker count, wave size or frame budget.
- **Maths**: `-ffp-contract=off`, no fast-math; trig through `ages::dmath`. We don't promise bit-identity *with Unreal* (UE uses `float` in places we keep `double`, and different trig), but we do promise run-to-run and Linux/Windows identity; `AGES_CAP_DETERMINISTIC` is set once the cross-build test passes.

---

## 7. Execution

### 7.1 Waves

Libraries own no threads (ARCHITECTURE §4). A frame runs zero or more **waves**:

```
exec_begin(world, params, &plan)          MAIN: advance scheduler, start cells, pick ready work items
  status WORK:  run exec_run_range(world, begin, end, worker_index) over [0, plan.work_count)
                as an engine parallel-for                                  RANGE
                exec_end(world, &stats)    MAIN: commit outputs, release inputs, finish cells, diff batches
  status WAITING_HOST: answer host queries, then exec_begin again
  status IDLE:  nothing to do
```

`exec_run_blocking(budget_ns)` does the same loop internally with `host.parallel_for` (CLI host, editor tools, tests).

A **work item** is one task phase or one slice of a task:

| Phase | Runs as | What it does |
|---|---|---|
| `prepare` | one item | reads inputs, decides the slice count, may issue host queries |
| `slice[i]` | `n` items | processes a contiguous element range into slice-local output |
| `finish` | one item | merges slices in order, builds the output data items |

Nodes that don't split implement only `execute` (one item). Splitting matters for the heavy nodes: surface sampler (by sampling rows), transform points, density filter, spatial noise, attribute nodes and spawner packing; self-pruning and difference split by spatial bins.

`exec_begin` picks items in priority order: cells by scheduler priority, then within a cell by topological index, up to `max_work_items`. Inputs of a ready task are complete and immutable, so items in one wave never depend on each other.

**Per-worker scratch.** `exec_run_range` gets `worker_index < params.worker_count`; the library keeps one bump arena per worker, reset at `exec_end`. Allocations that outlive the wave (output data) go through `host.mem_alloc`, which is thread-safe.

### 7.2 Dynamic culling

Ported from UE: when a task finishes with some output pins inactive (a `BRANCH` sending to A, a `SWITCH` choosing one option, a filter producing nothing on a pin that is marked "deactivate when empty"), the executor evaluates the pin-dependency expressions of downstream tasks and culls those whose required pins are all inactive. Culled tasks produce empty outputs and count as `tasks_culled`.

### 7.3 Cells and requests

- `generator_request(GENERATE, bounds)` queues missing cells inside `bounds` (or all); `REFRESH` queues dirty cells only; `REGENERATE` queues cells and bypasses the cache; `CLEANUP` removes outputs (events `BATCH_REMOVED`, `CELL_CLEANED`).
- `max_new_cells` caps how many cells start per `exec_begin` (frame smoothing).
- A cell completes when all its tasks are done; then its spawn batches are diffed against the previous ones and events are queued (§9).

### 7.4 Host queries

Nodes that need the scene (`WORLD_RAYCAST`, `WORLD_RAY_HIT` sampling, raycast projection) push query requests during `prepare` or a slice and return "need queries". At `exec_end` the library gathers them into a world queue with ids. The host fetches them (`queries_fetch`, MAIN), runs them in batch (Unity: `RaycastCommand.ScheduleBatch`), and submits results (`queries_submit`, any order, any number of calls). The task resumes at its next phase with results in query order. While only queries are pending, `exec_begin` returns `WAITING_HOST`. This replaces UE's game-thread world queries and keeps RANGE calls free of callbacks.

### 7.5 Runtime generation

For `RUNTIME` generators the scheduler runs in `exec_begin` (unless `AGES_PCG_EXEC_NO_SCHEDULER`):

- Generation radius per grid size = `grid_radius.generation_radius` from the graph, else `2.0 × grid size`; cleanup radius = blob value, else `1.1 ×` the generation radius (UE defaults). Both are scaled by the generator's `*_radius_scale` and each source's `radius_scale`.
- Cells within the generation radius of any source are queued; cells beyond the cleanup radius of every source are cleaned.
- Priority (ported policy): `p_dist = 1 / max(distance_in_cells, 1)`; with a direction, `p_dir = lerp(0.5, 1, dot(dir, to_cell))`; final priority = normalised weighted sum (distance weight 1, direction weight 1 by default). Ties break by cell key, so order is deterministic.

---

## 8. Incremental regeneration and the cache

**Dirty cells.**
- `source_set` with a new revision computes a dirty box: `dirty_hint` if given, else old bounds ∪ new bounds; heightfields also diff tile CRCs to shrink the box. The box grows by each affected graph's influence margin (§5.2).
- Every generated cell of every generator whose graph reads that source (by kind mask and tags, resolved at compile time) and whose cell box overlaps the dirty box is marked dirty.
- `generator_update` with a new transform or extents dirties old ∪ new cells; a new seed, graph or parameters dirties all of its cells; a re-registered graph asset dirties every generator using it.
- Dirty cells regenerate on `REFRESH`, automatically for `RUNTIME` generators, and for `ON_CREATE` generators after a hot swap (§11).

**Cache key** (UE's rule, our implementation): `hash64(kind, kind_version, settings bytes after overrides, effective seed if the node uses seeds, input data CRCs in pin order including tags and pin labels, cell grid if the node is grid-dependent)`. The `INPUT` node's data is the generator box ∩ cell, so the cell enters the key through data CRCs and no special case is needed.

**Data CRCs.**
- Source data: `hash(source_id, revision)`; heightfield tiles have their own CRCs.
- Node output: by default `hash(task cache key, pin)`, cheap and exact.
- Kinds flagged `CONTENT_CRC` (samplers, filters; UE's "full output data CRC") hash their output content instead, so a downstream task hits the cache when an upstream change didn't change that output (for example a spline edit that moves no points in this cell).

**Cache store.** LRU over data items, budget `world_desc.cache_budget_bytes` (default 256 MiB), entries pinned while referenced by a running task or by inspection. Nodes flagged `NO_CACHE` (or with `AGES_PCG_NODE_NO_CACHE`) and nodes with host queries are never cached in v1.

---

## 9. Outputs

**Spawn batches.** Spawner nodes select an entry per point (ported weighted, by-attribute and weighted-by-category selectors; `rand_range(0, total_weight - 1)` on the point's stream), optionally fit point bounds to the entry's mesh bounds, pack selected attributes into per-instance custom floats (ported packer), and group instances per entry. One batch = (generator, cell, node, entry). Its id is `hash64` of those four, so identical generations produce identical ids; its `content_hash` is the hash of its instance data.

At cell completion the library diffs the new batches against the cell's previous ones: new ids → `BATCH_ADDED`; same id, different `content_hash` → `BATCH_CHANGED`; missing ids → `BATCH_REMOVED`. Unchanged batches produce no event, which is what keeps incremental updates cheap on the host side.

`batch_read(batch, first, origin, transforms, custom, seeds, &count)` copies instances out as float `ages_transform` relative to a host-chosen `origin` (floating-origin friendly), with optional custom floats and seeds. Negative-determinant transforms set `AGES_PCG_BATCH_REVERSE_CULLING` on separate batches (UE's reverse culling).

**Events** (`events_drain`): batch events, `CELL_GENERATED`, `CELL_CLEANED`, `GENERATOR_IDLE`, `NODE_ERROR` (code + node index; text in the log).

**Inspection** (editor). `inspect_set(gen, node, enable)` keeps that node's outputs for every cell of the generator (outside the cache budget). `inspect_data` lists data items per output pin, `inspect_attributes` the columns, `inspect_points` the points as `ages_pcg_point`, `inspect_values` one column's values as raw typed bytes. `node_stats` gives per-node executions, cache hits, culls, time and element counts.

---

## 10. C ABI

`ages_plugin_desc`: name `"pcg"`, `api_major` 1, `state_schema` 1, capabilities `STATE_SAVE | BATCH_JOBS | DEBUG_SNAPSHOT` (+ `DETERMINISTIC` once the cross-build test passes). The function table is `ages_pcg_api`; every function takes the plugin context first and returns `ages_result`.

| Group | Functions | Thread class |
|---|---|---|
| Graph assets | `asset_register`, `asset_unregister`, `asset_diagnostics` | MAIN, MAIN, READ |
| Worlds | `world_create`, `world_destroy` | MAIN |
| Sources | `source_set`, `source_remove` | MAIN |
| Generators | `generator_create`, `generator_update`, `generator_destroy`, `generator_request`, `generator_info` | MAIN ×4, READ |
| Generation sources | `gen_sources_set` (replaces the whole list) | MAIN |
| Execution | `exec_begin`, `exec_run_range`, `exec_end`, `exec_run_blocking` | MAIN, **RANGE**, MAIN, MAIN |
| Host queries | `queries_fetch`, `queries_submit` | MAIN |
| Outputs | `events_drain` (MAIN), `batch_info` (READ), `batch_read` (READ, also callable from jobs) | |
| Inspection | `inspect_set` (MAIN), `inspect_data`, `inspect_attributes`, `inspect_points`, `inspect_values`, `node_stats` (READ) | |
| Strings | `name_register` (MAIN), `strings_get` (READ) | |

Rules from ARCHITECTURE §2 apply: extensible structs start with `size, version`; batch arrays are `ages_cview`/`ages_view`; bad handles, null pointers and wrong sizes return errors and never crash; ids survive a swap.

**Typical host frame:**

```
gen_sources_set(world, cameras)                    // runtime generation
loop while frame budget left:
    exec_begin(world, {worker_count = N}, &plan)
    if plan.status == WORK:
        parallel-for [0, plan.work_count) -> exec_run_range(world, b, e, worker)
        exec_end(world, &stats)
    else break
queries_fetch -> batched raycasts -> queries_submit    // results used by the next wave
events_drain -> for each batch event: batch_info / batch_read -> renderer or prefab pool
```

---

## 11. Hot-swap

`state_save` writes these chunks (ARCHITECTURE §3 container; all `AGES_CHUNK_REQUIRED` except where noted):

| Chunk | Version | Payload |
|---|---|---|
| `PWLD` | 1 | worlds: handle, desc, space, seed quantum, interned names and strings |
| `PSRC` | 1 | per world: source id, kind, revision, tags, transform, bounds, tile CRCs (**not** the data) |
| `PGEN` | 1 | generators: handle, desc fields (params copied), request state |
| `PGSR` | 1 | generation sources |
| `PCEL` | 1 | per generator: cell key, state (generated / dirty / queued), batch ids |
| `PBAT` | 1 | spawn batches: info + instance transforms + custom floats + seeds |
| `PINS` | 1 | inspection toggles (optional) |

**Not saved:** graph assets and source data (host-owned; the binding re-registers assets in swap step 4 and re-sets sources with **the same revisions**, which the library recognises as no change), the result cache, in-flight tasks and pending queries.

**After `state_load`:**
- Cells that were running go back to the queue; outstanding query ids are forgotten (late results are ignored with a log line). The binding swaps only at a frame boundary after `exec_end`, so normally nothing is in flight.
- The cache is empty because the node code may have changed. All generated cells become **dirty-by-code**. `RUNTIME` and `ON_CREATE` generators refresh them automatically; others wait for `REFRESH` (the Unity editor sends it by default after a swap: "Regenerate after hot swap", on).
- Spawn batches are restored, so the scene keeps showing the old output until the regeneration's diff arrives; with unchanged node code the diff is empty.

---

## 12. Internal C++ boundary (`src/iface/`, ours; implemented by `epic/`)

So that the executor, cache and state code stay our own while data and nodes are ported, the two halves meet only here. We write these headers in its first hour exactly as below; We implement them.

```cpp
namespace ages::pcg {

// ---- data (pcg_data.hpp) -------------------------------------------------------
struct Data;                                  // ref-counted, immutable after publish
struct DataVTable {
    uint32_t kind;                            // AGES_PCG_DATA_* (one bit)
    void     (*destroy)(Data*, ages::Host&);
    uint64_t (*memory_bytes)(const Data*);
    uint64_t (*element_count)(const Data*);
    uint32_t (*content_crc)(const Data*);     // full content hash (CONTENT_CRC nodes)
    ages_pcg_dbox (*bounds)(const Data*);     // empty box for non-spatial kinds
    // inspection: fills ABI structs; null when the kind has no such view
    ages_result (*info_attributes)(const Data*, ages_pcg_attr_info*, uint32_t cap, uint32_t* n);
    ages_result (*read_points)(const Data*, uint64_t first, ages_pcg_point*, uint32_t cap, uint32_t* n);
    ages_result (*read_values)(const Data*, uint32_t name_id, int32_t domain, uint64_t first,
                               ages_view out, uint32_t* n);
};
struct Data {
    const DataVTable* vt;
    uint32_t refs;                            // touched only in MAIN
    uint32_t crc;                             // set at publish (key-derived or content)
    TagList  tags;                            // small inline array of interned tag ids
};

// ---- nodes (pcg_node.hpp) ------------------------------------------------------
struct PinSpec { uint32_t label; uint32_t direction; uint32_t data_mask; uint32_t flags; };

enum : uint32_t {                             // NodeKind::flags
    NODE_USES_SEED = 1, NODE_CONTENT_CRC = 2, NODE_SPLITTABLE = 4, NODE_HOST_QUERIES = 8,
    NODE_NO_CACHE = 16, NODE_SPAWNER = 32, NODE_CONTROL_FLOW = 64, NODE_DYNAMIC_PINS = 128,
};
enum class Step : uint32_t { Done, NeedQueries, Error };

struct NodeKind {
    int32_t  kind; uint32_t version; uint32_t flags;
    uint32_t settings_size;                   // sizeof the current settings struct
    const void* default_settings;             // used to fill missing trailing fields
    const PinSpec* pins; uint32_t pin_count;  // static pins (dynamic: pins_for)
    const char* name;                         // "SurfaceSampler": default-seed hash, logs
    bool     (*validate)(const void* settings, const Strings&, DiagSink&);
    uint32_t (*pins_for)(const void* settings, PinSpec* out, uint32_t cap);   // DYNAMIC_PINS
    float    (*influence)(const void* settings, const ages_space&);           // §5.2 margin
    Step     (*prepare)(TaskCtx&);            // may set ctx.slice_count, issue queries
    Step     (*run_slice)(TaskCtx&, uint32_t slice);
    Step     (*finish)(TaskCtx&);             // merge slices, publish outputs
};

struct TaskCtx {                              // one per task, owned by the executor
    ages::Host* host; const ages_space* space; Strings* strings;
    const void* settings;                     // after overrides, full current size
    int32_t seed;                             // effective node seed (§6)
    const InputPin* inputs; uint32_t input_count;   // per pin: Data* const* items, count
    OutputSink* out;                          // publish(pin_index, Data*), deactivate(pin_index)
    uint32_t slice_count;                     // set by prepare (default 1)
    void* task_state;                         // node-owned, freed by finish or on cancel
    Scratch* scratch;                         // per-worker bump arena (current worker)
    QuerySink* queries;                       // push_ray(...) -> index; results(...) after resume
    SpawnSink* spawn;                         // spawners: add_batch(node entry, instances)
    DiagSink* diag;
    const CellInfo* cell;                     // key, box, grid; generator box and transform
};

void register_nodes(NodeRegistry&);           // defined in epic/nodes/registry.cpp
void register_data_kinds(DataRegistry&);      // defined in epic/data/registry.cpp
}  // namespace ages::pcg
```

`prepare` and `finish` run as RANGE work items too (never MAIN), so heavy merges are parallel across tasks. A node that implements neither `prepare` nor `finish` runs `run_slice(ctx, 0)` once. Point and attribute types (`PointArray`, `AttrTable`, `Selector`) are declared in `epic/data/*.hpp` and used only by `epic/` code; `src/` sees data only through `DataVTable`.

---

## 13. Unity binding (`com.twest.ages.pcg`)

Unity 6000.7, URP 17.7. Depends on `com.twest.ages` (loader, `SystemHandle<TApi>`, hot-swap, About/EULA window), `com.unity.burst`, `com.unity.collections`, `com.unity.mathematics`; **optional** `com.unity.splines` (spline source compiled under `AGES_PCG_SPLINES` via `versionDefines`). Graph Toolkit is a built-in module used only by the Editor assembly.

**World space for Unity:** `up (0,1,0)`, `forward (0,0,1)`, `right (1,0,0)`, left-handed, `meters_per_unit 1`.

### 13.1 Components (runtime, ours)

| Component | Role |
|---|---|
| `ProceduralWorld` | One per scene (auto-created on demand). Owns the native world, registers graph assets, drives waves in the PlayerLoop with a per-frame time budget (default 2 ms play, 8 ms edit), answers host queries, drains events into the spawn layer. `[ExecuteAlways]` so generation works in Edit Mode |
| `ProceduralGenerator` | Graph asset, box size (gizmo + handles), seed, partitioned / grid size, runtime generation, generation and cleanup radius scales, parameter overrides (typed list built from the graph's parameters). Buttons: Generate, Cleanup, Refresh, Regenerate |
| `GenerationSource` | Marks a camera or player transform as a runtime generation source; optional direction from `transform.forward` |
| `ProceduralSourceTags` | String tags on a source object (→ name ids) |
| `TerrainSource` | Reads `TerrainData` heights (`GetHeights`), normals (computed natively when omitted), alphamaps as `U8`/`F32` weight layers named after terrain layers; listens to `TerrainCallbacks.heightmapChanged`/`textureChanged` and sends `dirty_hint` boxes |
| `SplineSource` | `SplineContainer` (Unity Splines); Bezier knots converted to Hermite (`leave = 3 * (out - pos)`, `arrive = 3 * (pos - in)`); listens to `Spline.Changed` |
| `MeshSource` | `MeshFilter` mesh via `Mesh.AcquireReadOnlyMeshData` (positions, indices, normals, colors, uv0) |
| `VolumeSource` | Oriented box with steepness |
| `PointSetSource` | Points from a `ProceduralPointSet` ScriptableObject or a list of child transforms |
| `ParameterSetSource` | A typed key/value table as `PARAMS` |

Every source component bumps its `revision` on change (transform, data, tags) and is pushed in `LateUpdate` in one batch; static sources cost nothing per frame.

### 13.2 Execution driver

- Each wave: `exec_begin` (main thread) → a `[BurstCompile] IJobParallelFor` over `work_count` calling `exec_run_range` through the `SharedStatic` table (`[NativeSetThreadIndex]` for `worker_index`, `worker_count = JobsUtility.ThreadIndexCount`) → `Complete` → `exec_end`. If Burst can't call the pointer (spike 0), the same job runs without Burst.
- Host queries: `queries_fetch` → `RaycastCommand.ScheduleBatch` with `QueryParameters(layerMask, hitBackfaces)` → complete next frame (or immediately in Edit Mode) → `queries_submit`. `hit_object` = the collider's instance id (or entity id on Unity versions that replace instance ids), widened to 64 bits.
- Waves stop when the budget is spent; the remainder continues next frame. Edit Mode uses `EditorApplication.update` with the same driver.

### 13.3 Spawning

- **Instanced meshes** (`INSTANCES` batches): one `BatchRendererGroup` per world; each spawn batch = one BRG batch with `unity_ObjectToWorld` / `unity_WorldToObject` (+ custom floats as DOTS-instanced float properties declared by the material's shader). Works with URP Lit (DOTS instancing). The graph's mesh entries map `asset_id` → (Mesh, Material[]); per-submesh draw commands. Fallback when BRG is unavailable: `Graphics.RenderMeshInstanced` in chunks of 1023 (no custom floats).
- **Prefabs** (`PREFAB` batches): pooled `Instantiate` under a hidden per-generator parent, at most `prefabsPerFrame` (default 200) per frame, grouped by cell so a cleaned cell returns its objects to the pool.
- **Debug** batches: drawn by the editor overlay only.
- Floating origin: batches are read relative to `ProceduralWorld.origin` (default zero).
- Generated output is **never saved into the scene**; it is regenerated (deterministically) on load. Baking to GameObjects or to an instances asset is milestone 3.

### 13.4 Graph assets and import

- Authoring file: `*.procgraph`, a Graph Toolkit graph (`ProceduralGraph : Graph`, `[Graph("procgraph", GraphOptions.SupportsSubgraphs)]`).
- `ProceduralGraphImporter : ScriptedImporter` loads it with `GraphDatabase.LoadGraphForImporter<ProceduralGraph>`, cooks it (`GraphCooker`, which writes the blob through the runtime `GraphBlobBuilder`, the same public C# API used to build graphs from code), and produces the main object **`ProceduralGraphAsset : ScriptableObject`**:
  - `byte[] blob`; `ulong assetId` (from the asset GUID, stable);
  - `MeshEntry[]` (asset_id → Mesh + Material[] + local bounds) and `PrefabEntry[]` (asset_id → GameObject), so the runtime never touches editor APIs;
  - `NodeMapEntry[]` (GTK node `Hash128` ↔ blob node index) for debugging;
  - `ParameterInfo[]` (name, type, default) for generator overrides;
  - subgraph `ProceduralGraphAsset` references (registered before their users).
- Units: the cooker writes host units; node defaults (cm, Z-up in the header comments) are converted when a node is created (§4.6).
- Dependencies: `ctx.DependsOnArtifact` on subgraphs and spawned assets' bounds.
- Validation: the importer runs `asset_register` + `asset_diagnostics` on an editor-only native context and turns diagnostics into import warnings and graph errors. A broken graph still imports (nodes with errors are culled), as in UE.
- Runtime registration: `ProceduralWorld` pins `blob` in a `NativeArray<byte>` and calls `asset_register(assetId, blob)`; the binding re-registers every asset after a hot swap (swap step 4).
- Assets referenced only from scenes ship normally; nothing editor-only is in the runtime asset.

### 13.5 Editor tools (about half the work)

| Tool | Built on | Notes |
|---|---|---|
| Graph editor | Graph Toolkit (`Unity.GraphToolkit.Editor` public API only) | Node classes per kind under `Editor/EpicDerived/Nodes/`, generated by `scripts/gen_pcg_nodes.py` from `ages_pcg_nodes.h` (fields, enums, defaults with "cm" conversion, pin tables) plus hand-written `partial` classes for custom UI. Typed ports: marker types `PointData`, `SplineData`, `SurfaceData`, `SpatialData`, `ParamData`, `AnyData`; `IsConnectionAllowed` mirrors the native data masks (e.g. surface → spatial ok; spatial → point ok via conversion). Override ports are optional input ports per overridable field. Blackboard variables = graph parameters; subgraphs = GTK subgraphs |
| Validation in the editor | `OnGraphChanged` + `GraphLogger` | Fast C# checks (required pins, cycles, type mismatches) on every change; native diagnostics after each import, mapped back to nodes through the node map |
| Live debug | `GraphVisualization` (`#if UNITY_EDITOR`) | Per-node state (culled, cached, error), point counts on wires, timing badges, for the generator selected in the scene |
| Data inspector | UI Toolkit `MultiColumnListView` | Spreadsheet of an inspected node's output (points + attributes), virtualised, per cell and per pin, with sort and search; uses `inspect_*` |
| Scene overlay | Scene view overlay + `Handles` | Points of the inspected node (density colour or attribute), cell grid with state colours, generator box handles, debug batches |
| Generator inspector | UI Toolkit | Generate / Cleanup / Refresh / Regenerate, per-generator stats (`generator_info`), parameter overrides |
| Profiler window | UI Toolkit | `node_stats` table: executions, cache hits, culled, time, elements |
| Node search | GTK search + our filter | By kind, title, tag |
| Hot-swap integration | `com.twest.ages` `OnSwapped` | Re-register assets, re-set sources, "Regenerate after hot swap" |
| About / EULA | `com.twest.ages` About window | EULA acceptance gating player builds, Engine Product notice, fork notice in `package.json` description (ARCHITECTURE §1a) |

### 13.6 Licence and names in the package

- `Runtime/EpicDerived/Generated/AgesPcgNodes.g.cs` and `Editor/EpicDerived/Nodes/**` are derived (they encode UE node settings): EULA header, published as source (EULA §4). Everything else is ours.
- `gen_bindings.py` needs a small extension: also discover `native/systems/*/epic/include/ages/*.h`, write their output to `Runtime/EpicDerived/Generated/`, and stamp the EULA header instead of the MIT line.
- No "PCG" or Epic product names in class, namespace or UI names: UI says "Procedural Graph"; namespace `Ages.Pcg` uses the system's short name (flagged for review, §16).

---

## 14. Test sample and validators

**Sample "Procedural Forest"** (`Samples~/ProceduralForest`, also opened by the validators from `Assets/AgesPcgSample/`):

- A 1 km × 1 km Terrain generated by a script (fBm heights, two layers: grass and rock by slope), a `SplineSource` river with a closed bank loop, a `VolumeSource` exclusion box around a clearing, and a `GenerationSource` on the camera.
- Procedural meshes created by the setup script (tree = cylinder + cone, rock = noisy icosphere, bush = sphere cluster) and two prefabs (a lamp post with a light, a fallen log with a collider). Nothing from Epic or Unity sample content.
- Graph `Forest.procgraph`: Terrain → surface sampler (0.1 pts/m²) → spatial noise into density → density filter → difference with river interior and exclusion box → transform points (random yaw, scale 0.8–1.2) → self-pruning → weighted mesh spawner (trees 6, rocks 2, bushes 3); a second branch samples the river spline and spawns lamp prefabs every 30 m with a raycast down onto the terrain collider.
- Generator: partitioned, 64 m cells, runtime generation around the camera.

**Batch-mode validators** (`Tests/Editor`, `-executeMethod Ages.Pcg.Tests.Validators.<Name>`, log `AGES-PASS`/`AGES-FAIL`):

| Validator | Checks |
|---|---|
| `Import` | sample graph imports with 0 errors; a deliberately broken graph reports the expected diagnostics on the right nodes |
| `Layout` | generated layout dump == `UnsafeUtility.SizeOf` / `Marshal.OffsetOf` for every PCG struct |
| `Determinism` | generate all cells with 1 worker and with all workers, twice each: identical batch ids and content hashes |
| `IncrementalSpline` | move one river knot: only cells overlapping old ∪ new spline bounds (+ margin) report `CELL_GENERATED`; other batches send no events |
| `IncrementalTerrain` | raise a 20 m patch of terrain: only overlapping cells regenerate |
| `RuntimeGen` | move the camera along a path: generated cell count stays within the radius bound; cells behind are cleaned |
| `Queries` | lamps sit on the terrain collider (raycast answers used) |
| `HotSwap` | swap `ages_pcg` mid-generation (two builds); final batches equal an unswapped run |
| `Perf` (report only) | 1 km² sample, all cells: time and points per second |

**Native tests** (ctest, no Unity): blob fuzzing, compile diagnostics, seeds and random stream golden values, per-node golden outputs, cache-hit rules, dirty-cell sets, wave-order independence (1 vs 8 workers, 1 vs 4096 items per wave), state save/load round trip, a swap test between two builds, and **axis equivariance**: the same scene described in a Z-up right-handed host and a Y-up left-handed host gives the same points mapped by the frame change.

---

## 15. Milestones

| | Scope | Exit |
|---|---|---|
| **M1** (ARCHITECTURE §8 first milestone) | M1 node set; heightfield, volume, points, params sources; unpartitioned and partitioned 2D generators; waves, cache, dirty cells; spawn batches + diffs; state save/load; Unity: world, generator, terrain + volume sources, BRG spawning, GTK editor for the M1 nodes, importer + diagnostics | A **code-built** graph (surface sample → noise density → self-prune → spawn) and the same graph built in the editor run deterministically in the CLI and in Unity, and a terrain edit regenerates one cell |
| **M2** | M2 node set; splines, meshes, host queries; runtime generation; prefab spawning; inspection, data inspector, scene overlay, profiler, live debug; hot swap in the editor; the full sample and every validator | All validators pass |
| **M3** | Multi-grid graphs (`GRID_SIZE`) and dynamic subgraphs (both done early in the runtime, see §18), mesh Poisson, baking, more attribute nodes, Windows check | Owner review |

---

## 16. Risks and open questions

1. **Editor scope.** UE's PCG editor is about 60k lines; ours targets the subset in §13.5. Graph Toolkit on 6000.7 is new (custom node views, visualization); expect API gaps. Mitigation: We start with the cooker and plain GTK nodes, custom views later.
2. **Burst calling native function pointers** (spike 0). Fallback: non-Burst job; waves are coarse, so the cost is small.
3. **Metadata simplification.** Typed columns instead of UE's entry/parent model; attribute nodes that rely on per-entry parent lookups behave the same but cost a column copy on write. Graphs that depend on exact metadata entry ordering may differ.
4. **Double precision memory.** 80-byte transforms per point; a 1 km² cell set at 0.1 pts/m² is ~100k points × ~140 B ≈ 14 MB, fine; dense grass graphs (10+ pts/m²) need the M3 option of float positions relative to the cell.
5. **Change detection in Unity**: `Spline.Changed` and `TerrainCallbacks` cover edits; transform moves need polling (`transform.hasChanged`). Undo/redo must bump revisions.
6. **BRG custom floats** need shader support (DOTS-instanced properties); the stock Lit shader gets transforms only.
7. **No physics in the library**: self-pruning collision mode dropped; raycasts and overlaps go through host queries.
8. **Name.** Namespace `Ages.Pcg` and file names use "pcg"; UE calls its plugin "PCG". "Procedural content generation" is a generic term, but you may prefer `Ages.ProcGen` to be safe. Decide before the port/D create assemblies.
9. **Dependencies.** The PCG work builds on the existing code.
10. **Hierarchical grids** (UE HiGen): the runtime runs them (coarse cells first, finer cells read them; `tests/runtime/test_grids.cpp`), but the editor cannot author grid radii or a default grid size yet (§18). Graphs authored in UE with multiple grid levels don't import anyway (no UE importer is planned).

---

## 18. As built: known gaps and differences

Ported from UE 5.9 under Epic's EULA (data model and nodes, `epic/`); the runtime, cache, scheduler and Unity binding are our own. What the system does not do yet, or does differently:

**Native library**
- All 45 node kinds in `ages_pcg_nodes.h` are implemented, each with a golden test (`tests/nodes/golden/`).
- `GRID_SIZE` (hierarchical grids) and dynamic `SUBGRAPH` (recursion up to depth 32, at most 65,536 tasks per cell) run in the runtime (our design, `tests/runtime/test_grids.cpp`, `test_subgraphs.cpp`). They are not ports of UE's node code and are not compared against UE outputs.
- Mesh sampler `AGES_PCG_MESHSAMPLE_POISSON` is reserved and not implemented (milestone 3).
- `WORLD_RAYCAST` has only the "In" pin: no "End Points" or "Bounding Shape" pins as in UE; segment end points come from `end_point_sel` on the input points.
- `ADD_TAGS` has no equivalent of UE's `bIgnoreTagValueParsing`.
- Defaults follow a newly placed UE node, not older header comments: `point_steepness` 1 for the surface, spline, volume and mesh samplers; `use_spatial_query` 0 in attribute filter thresholds. Library default lengths are host units for a metre host (voxel 1, ray length 1000, spline spacing 1); the header's cm comments are UE's values.
- `SWITCH` string options match ignoring ASCII case, as UE compares them, both in compile-time culling (`src/compile.cpp`) and in the node; non-ASCII letters must match exactly.
- The state format of this first release is schema 1 (chunk versions 1, `PCEL` carries each cell's export hash). A hot swap to a library with an incompatible state schema is refused and the old library keeps running (`tests/runtime/test_swap.cpp`).
- Self-pruning has no collision mode (no physics in the library, §16.7).

**Unity editor** (details in `EDITOR.md` §8)
- Grid radius and default grid size cannot be authored in the graph; nodes inside a subgraph have no live debug.
- Not built from `EDITOR.md`: a spawner node from a mesh dropped on empty canvas; the "Add default input", "Insert conversion node" and "Rename duplicate parameter" fixes; framing (not only highlighting) a node from the profiler; selecting a Data Inspector row by clicking its point in the Scene; colouring points by an arbitrary attribute (density, seed or own colour only).
- `Forest.procgraph` is built from the menu (`Tools/AGES/Procedural Graph/Build Forest Graph`), not committed.
- The package's icons are now drawn by `scripts/gen_editor_icons.py` in the house style. Same file names and GUIDs as before, so every `[Icon]` path still resolves.
