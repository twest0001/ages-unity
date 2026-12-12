# Destruction: design (ages_destruct)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **destruct**. It covers geometry collections (a hierarchy of fractured pieces), fracture authoring, strain-based cluster breaking, damage propagation, anchoring, removal of debris, destruction fields, and recorded playback, in the style of UE 5.9's destruction.

| Contract | What it is |
|---|---|
| `native/systems/destruct/include/ages/ages_destruct.h` | public C ABI (our code, MIT) |
| `native/systems/destruct/epic/internal/ages/epic/ages_destruct_epic.h` | internal C++ interface between the ported algorithms (`epic/`) and our glue (`src/`) |
| `native/systems/destruct/src/destruct_asset_format.h` | the cooked collection blob: written by the fracture/cook part, read by the runtime part |

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, in the local UE 5.9.0 source tree (§11).

---

## 0. Decisions at a glance

1. **One native library, two parts.** `ages_destruct` (system `destruct`) holds the **runtime** (clustering, strain, removal, fields, cache) and the **fracture and cook** part. One function table.
2. **The physics solver is not ours.** Systems never link each other (ARCHITECTURE §1), so destruct does not run a rigid-body solver. It decides *what breaks*, and emits **body operations** (create, change shapes, destroy, set velocity) that the host applies to a physics engine. The host feeds back **contacts** and **body states**. In Unity the engine is AGES `phys` (`com.twest.ages.physics`), in the same world as the rest of the scene. The ABI doesn't name `phys`, so another host can use its own physics.
3. **A piece is a node; a body is a set of nodes.** An intact object is one body. Breaking a cluster releases its children as new bodies, or as groups of still-connected children (islands of the connectivity graph). Each body's collision shapes are the convex hulls of its member nodes, **one shape per member, in a defined order**, so a contact's shape index names the node that was hit.
4. **Our own Voronoi cell construction; voro++ is not used.** UE's copy of voro++ is modified by Epic and uses engine types; upstream voro++ calls `exit()` on errors and needs libstdc++, which our libraries may not. A cell is a bounding box clipped by bisector planes, which is a short piece of our own code (`src/voronoi_cells.cpp`).
5. **Mesh cutting reuses `geom`'s ported code.** A piece is the source mesh cut by the planes of its cell, with caps from constrained Delaunay: `geom`'s ported `FMeshPlaneCut` and `ConstrainedDelaunay2`, linked **statically** as `ages_geomcore` (the same pattern as `ages_physcore`). Neighbouring cells cut with the same bisector plane, so faces match.
6. **Rendering is one mesh per collection, not one object per piece.** The cooked render mesh carries the node index on every vertex; the library writes one `ages_transform` per node into a GPU buffer; the vertex shader applies it. An unbroken object draws the original mesh.
7. **Fracture is authored as a recipe.** The Unity asset stores the source mesh and an ordered list of fracture and cluster operations with seeds. Rebuilding is deterministic, so builder sessions are not saved state and nothing needs migrating across a hot-swap.
8. **Deterministic.** Same asset, same inputs in the same order → the same breaks and the same ids, on both OSes.

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M1 | Cooked collections; uniform and clustered Voronoi, plane, slice and brick fracture; auto clustering; connectivity graph; strain from contacts and from the direct strain call; damage thresholds per level; propagation; body operations; Unity components, piece rendering, Fracture Editor window |
| M2 | Fields (radial and plane falloff, box, noise, vectors; strain, velocity, kill, anchor targets); anchoring; removal on break and on sleep; debugger window |
| M3 | Record and play back caches; radial fracture; cache player; state save and hot-swap in Play mode |
| Later | Noise on cut faces, cutting by arbitrary meshes, interior auto-UV atlases (UE `FractureAutoUV`), embedded geometry, proxy-geometry collections, a PhysX backend for the binding, runtime re-fracture |

**Out, and why:**

| Left out | Why |
|---|---|
| Chaos solver, collision, islands | `phys` (row 1) already ports them |
| `GeometryCollectionPhysicsProxy` (7k lines), `ClusterUnionManager`, physics-thread marshalling | Engine threading and replication glue; our host-operations model replaces it. Cluster unions (merging separate objects at runtime) are not in M1–M3 |
| `GeometryCollectionComponent`, scene proxy, UE virtual geometry and ISM render paths, `ISMPool` | UE rendering. ISM pooling helps only when pieces share a mesh; fractured pieces don't |
| `Voronoi` module and voro++ | Decision 4 |
| `PlanarCut`'s global mesh arrangement and noise remeshing, `GeometryMeshConversion` | Decision 5; only needed for noise on cut faces (Later) |
| Dataflow nodes, `GeometryCollectionPlugin` editor, Sequencer tracks | Editor/UObject code; our windows are our own |
| Level-set collision, tetrahedral facades | Convex hulls only (matches `phys` shapes) |
| Replication | a later `repl` system |

---

## 2. Port map (UE 5.9 → AGES)

**PORT** = ported into `epic/`, engine types removed. **ADAPT** = ported and restructured. **OWN** = our code. Paths under `Engine/Source/Runtime/Experimental/` unless they start with `Plugins/`.

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Chaos/Private/Chaos/PBDRigidClustering.cpp` | 3140 | **ADAPT** | `ReleaseClusterParticlesImpl`, `HandleConnectivityOnReleaseClusterParticle`, `FindIslandsInChildren`, `BreakingModel`, `ComputeStrainFromCollision`, `BreakCluster`, momentum restore. Particle handles become node and body indices |
| `Chaos/Private/Chaos/PBDRigidClusteringAlgo.cpp` | 539 | **ADAPT** | Island and breaking-event details |
| `Chaos/Private/Chaos/StrainModification.cpp` | 315 | **SKIP** | User callback plumbing |
| `Chaos/{Public,Private}/Field/FieldSystemNodes.*`, `FieldSystemTypes.h`, `FieldSystemNoiseAlgo.cpp` | ~2.1k | **ADAPT** | Node classes become a flat array of tagged records evaluated over batches of sample positions |
| `Chaos/Private/GeometryCollection/Facades/CollectionAnchoringFacade.cpp`, `CollectionRemoveOnBreakFacade.cpp`, `CollectionConnectionGraphFacade.cpp` | ~450 | **PORT** | |
| `GeometryCollectionEngine/Private/GeometryCollection/GeometryCollectionEngineRemoval.cpp` | 263 | **PORT** | Decay and shrink timers (the sleep and break removal rules) |
| `Plugins/Experimental/ChaosCaching/.../ChaosCache.cpp`, `Adapters/GeometryCollectionComponentCacheAdapter.cpp` | ~2.2k | **ADAPT** | Keyframed per-body tracks with break events; our own blob format |
| `Plugins/Experimental/Fracture/Source/FractureEngine/Private/FractureEngine{Fracturing,Sampling,Utility}.cpp` | ~2.4k | **ADAPT** | Site generation (uniform, clustered, radial, grid/brick, plane, slice), min-volume handling |
| `Plugins/Experimental/ChaosEditor/Source/FractureEditor/Private/FractureToolRadial.cpp` | ~200 | **PORT** (subset) | The radial site pattern, in `epic/fracture_radial.cpp` |
| `.../FractureEngineClustering.cpp`, `Chaos/.../GeometryCollectionClusteringUtility.cpp` | ~2.3k | **ADAPT** | Auto cluster, flatten, level recompute |
| `Chaos/.../GeometryCollectionProximityUtility.cpp` | 928 | **ADAPT** | Neighbour detection, contact areas, and the connection graph (5.9's default connects all Delaunay neighbours; the touching pieces stand for them) |
| `Chaos/.../GeometryCollectionConvexUtility.cpp`, `FractureEngineConvex.cpp` | ~4.2k | **ADAPT** (subset) | One hull per node, cluster hull from children, overlap shrink. Hull computation itself is `geom`'s ported `ConvexHull3` |
| `Plugins/Experimental/PlanarCutPlugin/.../PlanarCut.cpp` | 2485 | **ADAPT** (subset) | Cell-to-cut orchestration, interior face ids and UVs, tiny-fragment handling |
| `GeometryCollectionEngine/Public/GeometryCollection/GeometryCollectionObject.h` | — | **ADAPT** | Defaults only (damage thresholds 500000 / 50000 / 5000, propagation on, break factor 1, shock factor 0, removal times). Defaults live in `epic/` |

Third-party notices in the folders above: only `Voronoi/Private/voro++/Voro++.tps`, and voro++ is not used. Eigen is already vendored by `geom` (MPL-2.0, unmodified); destruct adds no library.

---

**What has been checked.** The whole 5.9.0 source is in the local UE 5.9.0 source tree (no fetching needed). Checked against it and ported: `PBDRigidClustering.cpp` (release rule, propagation, collision strain, the default Delaunay connectivity), `GeometryCollectionPhysicsProxy.cpp` (threshold by level, strength model), `FieldSystemNodes.cpp` (radial, plane and box falloffs, falloff curves), `GeometryCollectionEngineRemoval.cpp` and `UGeometryCollectionComponent`'s removal updates, the damage defaults. **All other rows were mapped from file names and sizes: unverified.** The track that ports a row reads it first.

**Known differences from 5.9.** Contact strain goes to the piece whose shape was hit (5.9: the child nearest the contact with propagation, every touching child without). No maximum simulated level. A removed cluster shrinks as one piece (5.9 crumbles a sleeping cluster into its children). "Slow" uses body velocity. Noise and random vectors are our own hashes. A kill field removes single pieces (5.9 disables whole particles); a body that this cuts in two splits on the next step.

**State of the code.** Fracture is own code (convex clipping) for convex source meshes only; `ages_geomcore` is not linked, so concave meshes and edit-merge answer `UNSUPPORTED`; radial fracture is the 5.9 radial tool's site pattern (`epic/fracture_radial.cpp`: exponent 1, no radial noise or axial variability) fed to the same Voronoi cut; caches are not written.

## 3. Folders

```
native/systems/destruct/
  CMakeLists.txt                         A   ages_add_system(destruct ...)
  include/ages/ages_destruct.h           ours
  epic/internal/ages/epic/ages_destruct_epic.h   ours (derived)
  epic/cluster_*.cpp  epic/field_*.cpp  epic/removal.cpp  epic/cache.cpp  epic/defaults.cpp   A
  epic/fracture/*.cpp                    B
  src/destruct_asset_format.h            ours
  src/plugin.cpp handles.* asset.cpp world.cpp state.cpp   A
  src/builder_*.cpp voronoi_cells.cpp cook.cpp   B
  tests/fracture_*.cpp                   B
  tests/runtime_*.cpp abi_*.cpp fuzz_*.cpp space_*.cpp   C
native/hosts/cli/scenarios_destruct.c    C
Packages/com.twest.ages.destruct/        D
```

---

## 4. Data model

**Collection asset** (cooked blob, host-chosen `asset_id`): nodes in **breadth-first order** (root first, so a parent's index is below its children's and siblings are contiguous). Per node: parent, first child, child count, level, flags (leaf, anchored, no-break), rest transform in collection space, volume, mass, centre of mass, inertia, hull vertex range, render range. Plus hull points, connection edges between siblings (with contact area), damage settings, removal settings. Layout: `src/destruct_asset_format.h`.

**World**: objects, bodies, queued operations and events. **Object**: one instance of an asset: released bits, accumulated internal damage per node, anchor bits, removal timers, member list per body. **Body** (`ages_destruct_body`, a library handle): object, member nodes (ordered: that order is the shape order), dynamic/kinematic/static, last state fed by the host.

**Damage models** (as UE): `THRESHOLD` (a node breaks when strain on it exceeds the threshold of its level, or its size-specific one), `STRENGTH` (threshold from material strength × connection area). Strain is an impulse in kg·host-units/s. UE's defaults are in cm, so the library scales them by `0.01 / meters_per_unit` (in a metre host: 5000 / 500 / 50 N·s for levels 0 / 1 / 2).

**Breaking rule** (per step, in body id then member order): a member's strain is the larger of its collision/applied strain and the strain propagated to it earlier (UE takes the maximum, not the sum) → each member with strain ≥ threshold is released. A node of level *L* uses `thresholds[L − 1]`. With propagation on, the excess × `break_factor`, divided by the number of connections, passes to each connected sibling (a member that held passes `shock_factor` × strain); it is evaluated on the next step → remaining unreleased siblings are split into connected islands; each island becomes one body (or stays the parent body if it is the only one) → anchored islands stay kinematic.

---

## 5. C ABI

Full text in `ages_destruct.h`. Table `ages_destruct_api`.

| Group | Functions | Marking |
|---|---|---|
| Fracture | `builder_create`, `builder_destroy` / `builder_fracture`, `builder_cluster`, `builder_edit` / `builder_sites`, `builder_nodes`, `builder_render_mesh`, `builder_cook`, `default_cook` | MAIN / OBJECT / READ |
| Assets | `asset_register`, `asset_unregister` / `asset_info`, `asset_nodes`, `asset_edges`, `asset_hull` | MAIN / READ |
| Worlds and objects | `world_create`, `world_destroy`, `object_create`, `object_destroy` / `object_info` | MAIN / READ |
| Input | `bodies_set_state`, `contacts_add`, `strain_apply`, `fields_apply` | MAIN |
| Step and output | `step`, `ops_drain`, `events_drain` / `body_info`, `body_shapes` | MAIN / READ |
| Rendering and fields | `pieces_write_range`, `field_sample_range` | RANGE |
| Cache | `cache_record_begin`, `cache_record_end`, `cache_register`, `cache_unregister`, `cache_play`, `cache_stop` | MAIN |
| Debug | `debug_snapshot` | READ |

### 5.1 Frame contract (host side, once per physics step)

1. Step the physics engine.
2. `bodies_set_state` for every awake destruct body, and `contacts_add` for contacts on destruct bodies (both read from that step).
3. Gameplay: `strain_apply`, `fields_apply`.
4. `step(dt)`.
5. `ops_drain` until empty; apply **in order** to the physics engine. `events_drain` for effects and sound.
6. `pieces_write_range` into the mapped GPU buffer (jobs).

Breaks therefore take effect one physics step after the impact. Chaos re-solves within the frame; to hide the difference the library restores a fraction of the colliding body's pre-impact velocity (`breaking_momentum_keep`, `AGES_DESTRUCT_OP_BODY_SET_VELOCITY` on the *other* body, identified by the `other_user` value of the contact).

### 5.2 Validation

Handles are checked by generation; `size`/`version` structs by the usual rule; NaN/Inf → `AGES_ERR_INVALID_ARG`; asset, cache and state blobs are untrusted (every offset, count and parent link checked, parent < child enforced, fuzzed). Limits: 65536 nodes per asset, 32 levels, 4096 hull points per node.

### 5.3 Spaces and units

Everything is in the host's space and units. The cooked asset records `meters_per_unit`; registering it under a different one returns `AGES_ERR_UNSUPPORTED` (re-cook). No axis is assumed: brick fracture and plane fields take their axes in their options.

---

## 6. Threading

MAIN calls are single-threaded in v1 (no `AGES_CAP_HOST_PARALLEL`). `builder_fracture` is OBJECT: distinct builders may run on distinct workers, and it may use `host->parallel_for` over cells (offline work). `pieces_write_range` and `field_sample_range` are RANGE: they read world data and write only their own output slice.

## 7. State and hot-swap

Chunks: `DSHD` (world handle pool), then one `DSWD` per world: config, object and body handle pools, objects (asset id and content hash, per-node flags, damage, strain, owner), bodies (members, type, last state, removal timers), undrained ops and events; `DSCP` cache playback once caches exist. Assets and registered caches are re-registered by the host before `state_load` (swap step 4). Ids survive, so the host's body map stays valid. Builder sessions and an active recording are **not** saved: a swap invalidates builder handles (the editor rebuilds from the recipe) and ends a recording with an event.

Capabilities: `STATE_SAVE | BATCH_JOBS | DETERMINISTIC | DEBUG_SNAPSHOT`.

---

## 8. Unity binding (`com.twest.ages.destruct`)

Depends on `com.twest.ages`, `com.twest.ages.editor`, `com.twest.ages.physics`, URP 17.7, Burst, Collections, Mathematics. `package.json` carries the fork notice and licence text like `com.twest.ages.sky`.

| Piece | Content |
|---|---|
| `DestructSystem` | `SystemHandle<AgesDestructApi>`; re-registers assets and caches on swap |
| `AgesDestructionWorld` | component; sits next to an `AgesPhysicsWorld`; runs §5.1 after the physics step; maps destruct body ↔ phys body (`AgesPhysicsWorld.Handle` and the phys function table are public) |
| `PhysBridge` | turns ops into `bodies_create` / `body_set_shapes` / `bodies_destroy` / `bodies_apply`, and phys `contacts_get` into destruct contacts. Behind an `IDestructPhysics` interface (PhysX later) |
| `AgesDestructible` | component: collection asset, anchoring flags, damage scale; draws the source mesh until the first break |
| `AgesDestructionField` | component: radial strain / impulse / anchor box, one-shot or continuous |
| `AgesDestructionCachePlayer` | component |
| `DestructCollectionAsset` | ScriptableObject: source meshes, materials (outside, inside), **recipe**, cooked blob, generated render mesh, phys hull blobs (cooked with phys `convex_cook` at import) |
| Rendering | `DestructPieceRenderer`: one `GraphicsBuffer` of piece transforms per asset, `Graphics.RenderMeshPrimitives` instanced; shader `AGES/Destruction/Lit` plus a Shader Graph function `AgesDestructPiece.hlsl` |

### Editor windows (`docs/EDITOR-UX.md`)

| Window | Path | Content |
|---|---|---|
| Fracture Editor | `Window/AGES/Destruction/Fracture Editor` | preview viewport with explode slider and colour by cluster level; node tree (virtualised); method panel with site preview; Fracture, Cluster, Delete, Merge, Anchor; recipe list (reorder, toggle, replay); damage and removal settings; stats and validation with fix buttons (non-closed mesh, tiny pieces, hull over vertex limit) |
| Destruction Debugger | `Window/AGES/Destruction/Debugger` | live objects and bodies, strain per node, connection graph overlay in the Scene view, op and event log, timings, library chip |
| Cache window | `Window/AGES/Destruction/Caches` | record in Play mode, scrub with `TimelineStrip` |

Plus `AgesInspector` for every component and asset, Scene overlays for fields and anchor boxes, `Assets/Create/AGES/Destruction/Collection`, `GameObject/AGES/Destruction/…`, `Tools/AGES/Destruction/Validate All`, drag a mesh onto the Project window menu to make a collection.

---

## 9. Dependencies

| On `main` | Used for |
|---|---|
| core, loader, binding generator | the usual |
| `phys` (rigid bodies, hull cooking, contacts) | host side only; no native link. `AGES_PHYS_MAX_SHAPES_PER_BODY` (256) bounds a body's shape list: a body with more members than `max_shapes_per_body` collides with its **cluster hull** (one shape) until it breaks |
| `geom` epic code | static link, `ages_geomcore` (We add the target to `native/systems/geom/CMakeLists.txt`; no source change) |
| `native/portcore` | UE core shims for the ported fracture code |
| `com.twest.ages.editor`, `com.twest.ages.physics` | Unity |

## 10. Tests and validator

- **ctests** `ages_destruct_*`: breaking (two-level cube: below threshold holds, above releases, ids stable); propagation along a bar; islands (cut a chain in the middle → two bodies); anchors; removal timers; each field node against hand values; fracture volume conservation (sum of piece volumes = source volume within 0.1 %), closed pieces, matching neighbour faces, determinism (two runs, same blob bytes); space invariance (Z-up right-handed vs Y-up left-handed); state round trip; schema-2 swap refusal; fuzz of asset, cache and state blobs; invalid handles and sizes.
- **CLI** `scenarios_destruct.c`: a wall hit by a scripted contact sequence through `ages_loader`, with a toy ballistic "physics" in the host; hot-swap every N steps; state blobs equal to an uninterrupted run.
- **Unity validator** `Ages.Destruct.Editor.DestructValidation.Run` (batch): layout dump check, build the sample collection from a recipe, drop it, assert break counts and `AGES-PASS`/`AGES-FAIL` lines; a screenshot of the intact and broken states.

## 12. Risks and open points

1. **Body and shape churn**: large collections create hundreds of bodies in one step. `bodies_create` is batched; measure first, then cap releases per step (`max_releases_per_step`).
2. **One-step delay** in breaking (§5.1). If it looks wrong, the host can sub-step.
3. **Contacts only name pairs**: `phys` `contacts_get` gives one point per shape pair and the summed normal impulse, which is what Chaos uses (accumulated impulse). Resting contacts are filtered by `min_impulse`.
4. **Cut robustness** on concave or open source meshes. M1 requires closed meshes; the editor reports open ones.
5. **Patents**: none flagged for this row in SCOPE-ALL §2/§6.
