# Geometry processing: design (`ages_geom`)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES). The contract is committed and compile-checked:

| File | What it is |
|---|---|
| `native/systems/geom/include/ages/ages_geom.h` | The public C API of the `geom` system library (our own code, MIT): 38 functions, 37 structs |
| `native/tests/headers/check_geom_headers.sh` + `geom_headers_check.c` | Header check: gcc, clang, MinGW; C11 and C++17; `-Wall -Wextra -Wpedantic -Wpadded -Werror`; 8-byte alignment asserts |
| `port-files.tsv` (working notes, not published) | Every UE 5.9 file to port (266 files), with its line count and port, from the include closure of each track's entry files |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_geom_headers.sh` prints `AGES-PASS geom headers`. `scripts/gen_bindings.py` parses the header into `com.twest.ages.geom` (61 structs, 38 table entries; struct arrays become `uvs_0..uvs_7`), and its `layout_dump.c` compiles and runs. That needs one line in the generator's `SYSTEMS` map (§13.3).

No contract header is derived from Epic code, so there is no `native/systems/geom/epic/include/`. Option fields mirror UE's settings by meaning (as `ages_retarget.h` does), but the structs, names and layouts are ours.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched by blob SHA into a local copy of the source (§12).

---

## 0. Decisions at a glance

1. **One library, `ages_geom` (system name `geom`).** It links ported code, so the binary is EULA-covered. It has no GPU part.
2. **A shared, UE-shaped core shim, `ages_portcore`** (our own code, MIT, static). GeometryCore leans on UE's `Core` module everywhere: `TArray`, `TSet`, `TMap`, `TFunctionRef`, `TOptional`, `TUniquePtr`, `TVector<double>`, `FMath`, `ParallelFor`, `FCriticalSection`, `check`. We **write those APIs from scratch** on the host allocator instead of rewriting 110k lines. This includes the C++ runtime stubs that `-nostdlib++ -z defs` needs (§3.2). The proposed home is `native/portcore/`, shared with `phys`, `destruct`, `sdf` and PCG, who need the same; this is decision 1 in §14.
3. **Minimal-diff port.** Ported files keep Epic's type and function names (`FDynamicMesh3`, `TMeshAABBTree3`, `FMeshBoolean`) inside `namespace ages::geom` (was `UE::Geometry`). This deviates from the animation tracks' "rename to our style" rule, on purpose: about 110k lines must stay diffable against the next UE release (re-port drift), and none of these names cross the ABI or are trademarks. Changes are made only where our rules force them (§2 legend).
4. **The mesh is UE's dynamic mesh**, with its attribute set: up to 8 UV layers; normal, tangent and bitangent layers; colours; material ids; polygroups. Import **welds** identical positions by default, so attribute seams become overlay splits and booleans see closed solids. Export splits vertices again at seams (§4).
5. **Meshes are library state and survive a hot-swap.** An earlier idea was that meshes be dropped and re-created by the host. Instead every mesh is written to the state blob exactly (ids, free lists and change stamp included), so editor sessions and cached handles keep working through a swap (§7).
6. **Threading: a new OBJECT class plus RANGE queries.** Operations are pure functions of their input objects, so they are marked OBJECT: they can run on any host thread, concurrently with other calls that touch different objects. Ray, closest-point and winding queries are RANGE batches. **No ABI addition is needed:** the existing `ages_host_api.parallel_for` is used inside an OBJECT call only when the caller sets `AGES_GEOM_EXEC_PARALLEL` (§6). Section 13.1 gives the exact wording diff for ARCHITECTURE §4.
7. **Deterministic by contract.** Results are bit-identical whether or not the call runs in parallel, and for any worker count. Parallel sites use fixed chunking and ordered reductions; the order-dependent ones are adapted or kept serial (§6.3).
8. **Conventions are declared, not assumed.** Triangle facing and UV origin are set by `config_set`. The library keeps UE's internal facing, outward = `cross(c−a, b−a)` (`VectorUtil::Normal`, FastWinding's −2), and swaps b and c at the API boundary. Only primitives read `ages_space` (§8).
9. **Third party.** Eigen 3.4.0 (MPL-2.0, now allowed) is kept unmodified in `third_party/` with `EIGEN_MPL2_ONLY`. xatlas (MIT) and MikkTSpace (zlib) are vendored from upstream. Shewchuk's predicates come as UE's lightly adapted copy, in `epic/`. **Not used:** Clipper2 (it needs STL and exceptions; only the polygon-union path wanted it), fTetWild (tet meshing waits for the soft-body system), and GTEngine (only the min-volume box and sphere, which are not in scope). See §11.
10. **Scope: about 110k Epic lines across 266 files**, split over three native tracks by include closure. Everything else in GeometryProcessing and GeometryScripting waits for a consumer to ask (§1).

---

## 1. Scope and milestones

| M | Content |
|---|---|
| M0 | `ages_portcore`, then the dynamic mesh, attribute set and overlays compiling as `ages_geom` stubs (**the contract commit** that the other tracks wait on) |
| M1 | Arrays import/export round trip, primitives, info/check/list/copy/append/transform/compact, AABB tree, fast winding, RANGE queries, state save/load, the CLI scenario. ctest against brute force |
| M2 | **For destruction:** boolean (7 modes), self-union, plane cut with CDT/simple/minimal caps (and the other side), hole fill (minimal, fan, ear clip, planar), edge weld, orientation repair, components, extract, convex hull. Fuzzed: never crashes, and returns `AGES_ERR_*`/`AGES_GEOM_ERR_*` |
| M3 | Simplify (4 quadrics, 5 targets, constraints), remesh, normals, tangents (MikkT, averaged), UV unwrap (atlas, patches, box, conformal, spectral), UV pack |
| M4 | Voxel ops: marching cubes from a host grid, solidify (voxel wrap), morphology, mesh → SDF grid |
| M5 | Unity: `com.twest.ages.geom`, editor Geometry Tools window, import recipes, runtime boolean and slicer demos, validators |
| later | Tet meshing with fTetWild (for `flesh`); skin-weight, bone and morph-target layers (for `custom`); mesh-mesh cut as an op; polygon booleans without Clipper2; bevel, extrude, inset, offset (GeometryScripting surface); texture baking (`Sampling/MeshMapBaker`) |

**Consumers and what they get first:** `destruct` M2 (plane cut with both sides, boolean, weld, components/extract, hull for collision); `sdf` M4 (`op_sdf`, winding); PCG geometry nodes M1–M3; `custom` waits for the skin-weight layers (later). Per the notes, add an operation only when a consumer asks.

**Not in scope:** `GeometryFramework` (UObject components), `MeshConversion` (UE mesh formats; our own array import replaces it), `MeshModelingToolset` and `InteractiveToolsFramework` (editor tools), and GeometryScripting's UObject layer.

---

## 2. Port map (UE 5.9 → AGES)

Legend: **PORT**: minimal-diff port into `epic/` (namespace, includes, Core types through portcore, `check` → our assert). **ADAPT**: ported with structural changes, listed in the notes. **OWN**: our own code replaces it. **ENGINE**: Unity binding. **SKIP**: not used.

Paths are relative to `Engine/Source/Runtime/GeometryCore` (GC), `Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh` (DM) and `…/GeometryAlgorithms` (GA). Line counts are the `wc -l` of the files in `port-files.tsv`.

### 2.1 core (141 files, about 62k lines)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| GC `DynamicMesh/DynamicMesh3*.{h,cpp}` (`_Edits`, `_Queries`) | ~6.4k | **ADAPT** | Keep the data structure verbatim: `TDynamicVector` blocks, `FRefCountVector`, `FSmallListSet` vertex-edge lists, edges `[v0 v1 t0 t1]`, change stamps. Remove `FArchive` serialisation, the `TransactionallySafeMutex` (single-writer by contract), and AutoRTFM. Virtual functions stay (non-pure; vtables need no libstdc++ with `-fno-rtti`). Deleting destructors resolve to the portcore stubs (§3.2). `DynamicMesh3_Serialization.cpp` is **SKIP**; our state chunk replaces it (§7). |
| GC `DynamicMesh/DynamicMeshAttributeSet`, `DynamicMeshOverlay`, `DynamicMeshTriangleAttribute`, `DynamicAttribute`, `DynamicVertexAttribute`, `InfoTypes`, `MeshIndexMappings` | ~7k | **ADAPT** | Overlays (element ref counts, parent vertex per element, triangle element triplets), material id and polygroup layers, generic attached attributes keyed by our `FName` (a name id plus a string). **1.0 removes** skin weights, bone attributes, morph targets and sculpt layers (`#if AGES_GEOM_SKIN`): they pull in AnimationCore's `BoneWeights.h`, and no 1.0 consumer needs them. `SplitAllBowties` stays. |
| GC `Util/*` (`DynamicVector`, `RefCountVector`, `SmallListSet`, `IndexPriorityQueue`, `CompactMaps`, `IndexUtil`, `IteratorUtil`, `ProgressCancel` …) | ~6k | **PORT** / ADAPT | `FProgressCancel`'s `TFunction` cancel becomes a poll of `ages_geom_exec.cancel`. Progress scopes write `exec.progress`. `FText` messages are dropped (portcore stub). |
| GC root math and types (`VectorTypes`, `VectorUtil`, `MathUtil`, `BoxTypes`, `FrameTypes`, `TransformTypes`, `Quaternion`, `MatrixTypes`, `IndexTypes`, `SegmentTypes`, `TriangleTypes`, `Polygon2`, `MeshQueries`, `MeshAdapter`, `EdgeLoop`, `EdgeSpan`, `MeshBoundaryLoops`, `MeshRegionBoundaryLoops`, `DynamicMeshEditor`, `DynamicSubmesh3`, `VertexConnectedComponents` …) | ~19k | **PORT** | They sit on UE Core's `TVector`, `TVector2` and `TQuat`; portcore provides those (§3.2). `DynamicMeshEditor` is the workhorse for append, remove, duplicate and attribute copy. |
| GC `Spatial/MeshAABBTree3`, `FastWinding`, `SpatialInterfaces`, `DynamicMeshAABBTree3`, `PointHashGrid3`, `GridIndexing3` | ~3.8k | **PORT** | Query paths that use a `TArray` stack get a fixed-capacity stack in portcore (inline storage, no allocation) so RANGE never allocates (§6). |
| GC `Intersection/*`, `Distance/*` (ray–triangle, ray–box, triangle–triangle, point–triangle …) | ~4k | **PORT** | Header-only templates. |
| GC `CompGeom/ExactPredicates` + `CompGeom/ThirdParty/{Predicates.cpp,Predicates.inl,ShewchukPredicatesInterface.h}` | ~6.3k | **PORT** | UE's copy is Shewchuk's public-domain `predicates.c`, "adapted lightly" by Epic (float variants, `facing2d/3d`, `orient2d_origin`). It goes in `epic/` with **both** notices. `exactinit()` runs at plugin `init`; its globals are POD with no constructors. Relies on `-ffp-contract=off` and SSE2 doubles, which are already our flags. |
| GC `CompGeom/PolygonTriangulation`, `Curve/{DynamicGraph,GeneralPolygon2}` | ~1.9k | **PORT** | |
| GC `Selections/*` (connected components, face/edge/vertex selections), `DynamicMesh/MeshNormals`, `MeshTransforms`, `NonManifoldMappingSupport` | ~4.6k | **PORT** | `MeshTransforms::ApplyTransform` reverses orientation for mirroring transforms (used by `mesh_transform`). |
| GC `Generators/*` (grid box, sphere, box-sphere, capsule, sweep/cylinder, disc, rectangle, minimal box) | 3.7k | **PORT** | Built in UE's frame (X forward, Y right, Z up), then mapped to the host's `ages_space` axes, with a mirror fix (§8.3). |
| DM `MeshRefinerBase`, `MeshConstraints`, `MeshConstraintsUtil`, `Remesher`, `QueueRemesher`, `MeshWeights`, `Polygroups/{PolygroupSet,PolygroupUtil}` | ~5k | **ADAPT** | The "refiner family": shared by B's minimal hole filler and C's simplifier and remesher, so it lives in A. The optional `FDynamicMeshChangeTracker` (undo) is removed. `GroupTopology` is removed from `MeshConstraintsUtil` (one helper, not used by our ops). |
| GC `DynamicMesh3_Serialization`, `DynamicMeshChangeTracker`, `Tests/*`, `GeometryCoreModule` | — | **SKIP** | |

### 2.2 solids (65 files, about 26k lines)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| GC `Operations/MeshBoolean`, `MeshSelfUnion`, `MeshMeshCut`, `EmbedSurfacePath`, `LocalPlanarSimplify` | 5.3k | **PORT** | The boolean runs mesh-mesh cut → winding-number classification (`TFastWindingTree`, a `ParallelFor` over triangles, order-safe) → delete inside/outside → weld cut edges (`MergeEdges`) → optional planar simplify along new edges. `FCustomInsideMeshTest` (a `TFunction`) is kept internal only. |
| GC `Spatial/SparseDynamicOctree3`, `ZOrderCurvePoints`, `DenseGrid3`, `BlockedDenseGrid3`, `SparseGrid3`, `MeshWindingNumberGrid` | 4.2k | **PORT** | |
| DM `Operations/MeshPlaneCut` | 0.7k | **ADAPT** | `Cut()` + `HoleFill(ConstrainedDelaunayTriangulate, …)` / `SimpleHoleFill` / `MinimalHoleFill`. The "other side" is produced by cutting a copy with the negated plane. `CutWithoutDelete` and `SplitEdgesOnly` are kept for later. |
| DM `Operations/{MinimalHoleFiller, SimpleHoleFiller, PlanarHoleFiller, HoleFiller, HoleFillUtil}` | 1.3k | **PORT** | `MinimalHoleFiller` uses A's remesher (flip/smooth passes) and constraints. |
| DM `Operations/SmoothHoleFiller` (+ `SubRegionRemesher`, `ConstrainedMeshSmoother`, intrinsic Delaunay Laplacian) | 9k | **PORT** (B, after C) | `AGES_GEOM_FILL_SMOOTH`: the hole is filled, remeshed and smoothed to follow the surrounding surface. The smoothing solve is centred and normalised to the target edge length, so the result does not depend on the model's size. `OffsetMeshRegion`, `ExtrudeMesh` and `PolyEditing*` stay **later**. |
| GC `DynamicMesh/Operations/MergeCoincidentMeshEdges`, `SplitAttributeWelder`; DM `Operations/RepairOrientation`; GC `Selections/MeshConnectedComponents` (in A) | 0.6k | **PORT** | `op_weld`, `op_orient` (`OrientComponents` + `SolveGlobalOrientation` with an AABB tree), `op_components` / `op_extract` (via `DynamicSubmesh3` / editor append). |
| GC `CompGeom/ConvexHull3` | 1.9k | **PORT** | Uses `TConvexHullSimplificationSettings` (`max_vertices`, `skip_distance`). DM `MeshConvexHull` is **SKIP**: its post-simplify would pull in the simplifier. |
| GA `ConstrainedDelaunay2`; GC `CompGeom/Delaunay2`, `Curve/{DynamicGraph2,PlanarComplex}`, `HalfspaceTypes` | 3.5k | **ADAPT** | `AddWithIntersectionResolution` is removed. It is the only caller of `PolygonIntersectionUtils` → Clipper2. Plane-cut caps and planar hole fill call `ConstrainedDelaunayTriangulate`, which never uses it. |
| GC `Generators/MarchingCubes` | 1.2k | **ADAPT** | The parallel path appends vertices under a lock, so vertex order depends on timing. It is restructured into per-chunk buffers concatenated in chunk order, or run serially, to keep the determinism contract (§6.3). The input is our dense grid; `CancelF` becomes the exec poll. |
| GC `Implicit/{Solidify, Morphology, SparseNarrowBandMeshSDF, CachingMeshSDF, SweepingMeshSDF, GridInterpolant, ImplicitFunctions, SDFCalculationUtils}` | 4.6k | **PORT** | `op_solidify` = `TImplicitSolidify` (winding grid + marching cubes). `op_morphology` = `TImplicitMorphology`. `op_sdf` = narrow-band SDF sampled onto the caller's grid. UE's absolute defaults (`MeshCellSize = 1`, `ExtendBounds = 1`) become bounds-relative (§8.2). |
| GA `Curve/PolygonIntersectionUtils`, `ClipperUtils`, `ThirdParty/clipper/*` | — | **SKIP** | Clipper2 uses STL and throws. |

### 2.3 surface (60 files, about 32k lines, of which xatlas is 10.6k and vendored upstream)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| DM `MeshSimplification`, `MeshSimplificationQuadrics`; GC `QuadricError` | 4.6k | **PORT** | `TMeshSimplification<…>` for the four quadrics (`FAttrBasedQuadricErrord`, `FAttrBasedQuadricErrorV2d`, `FQuadricErrord`, `FVolPresQuadricErrord`). V2's 3×3 LDLT uses Eigen/Dense (allowed, §11). `SimplifyToMinimalPlanar` for PLANAR. `max_error` is squared before it reaches `MaxErrorAllowed`. |
| DM `Remesher`, `QueueRemesher` (in A) | — | via A | `op_remesh` is C's wrapper: `SetTargetEdgeLength`, passes, projection target = a copy of the input with its AABB tree. |
| GC `DynamicMesh/MeshTangents`; GA `DynamicMeshMikkTWrapper` | 1.4k | **PORT** | MikkT through upstream `mikktspace.c` (zlib); the UE wrapper is Epic code (`epic/`). |
| DM `Parameterization/{DynamicMeshUVEditor, PatchBasedMeshUVGenerator, MeshUVPacking, MeshRegionGraph, …}`; GC `Parameterization/{UVPacking, UVSpaceAllocator, MeshLocalParam, MeshDijkstra}`, `Polygroups/PolygroupsGenerator`, `Sampling/*`, `Clustering/*` | ~9.5k | **ADAPT** | ExpMap patches, box/planar projection, conformal and spectral conformal (Eigen solvers), quick pack. `UVPacking`'s `Async` and `UVSpaceAllocator`'s tasks become serial, or a host `parallel_for` with ordered merge. |
| DM `Solvers/*` (`MeshUVSolver`, `MatrixSolver`, `SparseMatrix`, `LaplacianMatrixAssembly`, `PrecomputedMeshWeightData`, `MeshLaplacian`, `MeshParameterizationSolvers`, …) | 4.2k | **ADAPT** | Eigen sparse solvers (SimplicialLDLT, SparseLU, BiCGSTAB). The intrinsic-triangulation Laplacian variants are **removed** (`IntrinsicTriangulationMesh` is 6k lines and only feeds those). `MemStack` → portcore arena. |
| GA `XAtlasWrapper` | 0.2k | **PORT** | Calls upstream xatlas (MIT) with `XA_MULTITHREADED 0`. The UE copy of xatlas is not used (§11). |

### 2.4 Not read: GeometryScripting

`Engine/Plugins/Runtime/GeometryScripting` was **not fetched** in the first step. The operation list comes from the notes and from what GeometryProcessing itself exposes; the option defaults in the header come from the GeometryCore/DynamicMesh settings classes. If a track wants to check a user-facing default there, it fetches the one file, records it in SOURCES.md, and copies nothing.

---

## 3. Libraries and folders

```
native/portcore/                              ages_portcore STATIC (our code, MIT, -fPIC) - proposed shared home (§14)
  include/ages/portcore/*.hpp                 containers.hpp (TArray, TSet, TMap, TSparseArray-lite, TBitArray, TInlineAllocator),
                                              function.hpp (TFunctionRef, TFunction on host memory), optional.hpp, unique_ptr.hpp,
                                              math.hpp (TVector, TVector2, TVector4, TQuat, TIntVector, FMath subset, TNumericLimits),
                                              parallel.hpp (ParallelFor, ParallelTransformReduce over the call's exec), lock.hpp
                                              (FCriticalSection = spinlock on <atomic>), assert.hpp (check/ensure/verify → log + trap
                                              in debug, log in release), name.hpp (FName = name id + string), text.hpp (FText stub),
                                              sort.hpp (Algo::Sort etc. on our own introsort), memstack.hpp (scratch arena)
  src/  cxxabi_stubs.cpp                      hidden operator new/delete (route to the host allocator through the per-image
                                              host pointer set at init), __cxa_pure_virtual (trap), __cxa_guard_* not needed
                                              (-fno-threadsafe-statics)
  tests/
native/systems/geom/
  include/ages/ages_geom.h                    contract (our code)
  src/                                        our code: plugin.cpp (desc, table, query), handles.cpp, convert_import.cpp,
                                              convert_export.cpp, primitives.cpp, spatial.cpp (query_range), state.cpp,
                                              exec.cpp (exec → FProgressCancel, parallel opt-in), ops_solid.cpp (B), ops_surface.cpp (C),
                                              ops_voxel.cpp (B), ops_internal.hpp
  epic/                                       ported files, keeping UE's relative layout:
    GeometryCore/{Public,Private}/...         e.g. epic/GeometryCore/Public/DynamicMesh/DynamicMesh3.h
    DynamicMesh/{Public,Private}/...
    GeometryAlgorithms/{Public,Private}/...
  tests/
native/third_party/eigen/  xatlas/  mikktspace/   upstream, unmodified, with LICENSE files (§11)
native/hosts/cli/scenarios_geom.c
```

### 3.1 Build

- `ages_add_system(geom …)` already compiles `epic/**/*.cpp`. The geom `CMakeLists.txt` adds the include roots `epic/GeometryCore/Public`, `epic/GeometryCore/Private`, `epic/DynamicMesh/Public`, `epic/GeometryAlgorithms/Public` and `native/portcore/include`, so the ported `#include "DynamicMesh/DynamicMesh3.h"` lines stay unchanged. It also links `ages_portcore` and adds the third-party include directories.
- `ages_portcore` contains no Epic code, so it can be shared freely. `ages_geom` is a EULA-covered binary (ARCHITECTURE §1a, last paragraph).
- UE Core headers that ported files include (`CoreMinimal.h`, `Containers/Array.h`, `Math/Vector.h`, `Async/ParallelFor.h`, `Misc/AssertionMacros.h` and so on, 65 in all; ) are provided as **forwarding headers in portcore under the same relative names**. Ported `#include` lines then need no edits. The forwarding headers contain only our includes and using-declarations.

### 3.2 C++ runtime without libstdc++

The system links with `-nostdlib++ -Wl,-z,defs`. Ported GeometryCore uses virtual destructors (deleting destructors reference `operator delete`), a few `new` expressions, and pure virtuals in interfaces (`IMeshSpatial`, `IProjectionTarget`, `IHoleFiller`). Eigen's `throw_std_bad_alloc` references `operator new` when exceptions are off. portcore's `cxxabi_stubs.cpp` defines these with hidden visibility:
- `operator new` / `new[]` (sized and aligned forms) → the host allocator through a per-image `const ages_host_api*` set in `init` and cleared in `shutdown` (a plain pointer; no constructor);
- `operator delete` (all forms) → host free;
- `__cxa_pure_virtual` → log + `__builtin_trap()`.

`check_unloadable.sh` must still pass: no GNU-unique symbols and no `__cxa_atexit`. Function-local statics with constructors in ported code (for example `static const FVector3d Axes[] = …`) are allowed only if they are constant-initialised. the port audits them with `nm` for `__cxa_guard`/`_GLOBAL__sub_I`.

---

## 4. Data model

### 4.1 Mesh

`ages_geom_mesh` → one `FDynamicMesh3` with an `FDynamicMeshAttributeSet`, plus the host's `user` value and a change stamp.
- **Positions** are double internally and float at the API. **Element ids** are int32 with gaps (UE's ref-count vectors); `mesh_compact` removes the gaps.
- **Layers:** UV overlays 0–7; normal overlay (layer 0), with tangent and bitangent overlays (normal layers 1 and 2, `EnableTangents`); colour overlay (float4); material id (int32 per triangle); polygroups (the mesh's triangle groups, layer 0). Attached attributes, skin weights and so on are not exposed in 1.0.
- **Overlay semantics** (UE): each overlay element has one parent vertex. A triangle names three elements whose parents are its three vertices. A seam is an edge where the two triangles disagree on an element. So one mesh vertex can carry several UVs and normals without splitting the topology, which is why booleans and remeshing work on imported game meshes.

### 4.2 Import (`mesh_set_arrays`, our code)

1. Validate: counts, `index_format`, every index < vertex count, finite positions, view strides ≥ element size. Views are untrusted.
2. **Weld** (default): sort input vertices by position bits (exact) or bucket them by `weld_tolerance` (`PointHashGrid3`), and map each input vertex to a mesh vertex. `IMPORT_NO_WELD` makes them 1:1.
3. Append triangles in input order, with **(a, b, c) → (a, c, b)** when the configured facing is AB_AC (§8.1).
   - An `AppendTriangle` that fails as non-manifold gets three duplicated vertices and is retried (UE's converters do the same). This sets `WARN_NONMANIFOLD_SPLIT`.
   - A degenerate triangle fails the import, unless `IMPORT_SKIP_DEGENERATE` is set.
4. Build each provided layer as an overlay. Elements are created per input vertex, then **elements with identical values on the same mesh vertex are merged** (exact compare). Smooth regions become shared elements and real seams stay split. This matches the round trip of §4.3.
5. Tangents: a float4 input becomes tangent and bitangent overlay elements, with bitangent = `cross(N, T) * w`, computed in host convention before the facing swap is applied to indices.
6. The change stamp increments; any spatial over the mesh becomes stale.

### 4.3 Export (`mesh_export_counts`, `mesh_export`, our code)

- An exported vertex is a unique tuple (mesh vertex, normal element, tangent element, colour element, UV element per exported layer). Tuples are ordered by mesh vertex id, then by element ids, so the output is deterministic.
- Triangles go in ascending id order, or grouped by material id (`EXPORT_BY_MATERIAL`, one `ages_geom_submesh` per id, ascending), with the facing swap applied.
- `mesh_export_counts` and `mesh_export` both run the tuple pass. That is O(T log T); it is not cached, which keeps both calls READ. The binding calls counts, allocates, then exports.
- Round trip: import → export with the same layers reproduces the input vertex set up to reordering and merging of bit-identical duplicates. The test checks this with a canonical sort.

### 4.4 Spatial

`ages_geom_spatial` → `TMeshAABBTree3<FDynamicMesh3>` over its mesh (by handle), plus `TFastWindingTree` with `SPATIAL_WINDING`, plus the mesh change stamp at build time.
- `query_range` fails the batch with `AGES_ERR_STATE` if the stamp differs (stale) or the spatial was never built.
- `mesh_destroy` fails while a spatial references the mesh.
- `ages_geom_spatial` is the cache `destruct`, `sdf` and PCG reuse for many queries on a static mesh.

### 4.5 Grids

Dense host grids (`ages_geom_grid`, `ages_geom_sdf_opts.values`), x fastest, on the host's axes. Values below iso are inside. `nx*ny*nz ≤ AGES_GEOM_MAX_GRID_CELLS`; voxel ops clamp their derived resolution to `SafetyMaxDimension` 4096 per axis and set `WARN_CLAMPED`.

---

## 5. The C ABI

The header follows ARCHITECTURE §2–§4 and the existing pattern: `ages_plugin_get`, an `ages_geom_api` table starting with `size, version`, handles from `AGES_DEFINE_HANDLE`, append-only structs with `size, version`, no implicit padding, and every function returning `ages_result`. The RANGE entry takes only the context, a **const pointer** to the batch and three `uint32_t` (Burst BC1064).

### 5.1 Function groups (38)

| Group | Functions | Class |
|---|---|---|
| Config | `config_set` | MAIN |
| Mesh lifetime | `mesh_create(user)`, `mesh_destroy`, `mesh_list` | MAIN, MAIN, READ |
| Mesh content | `mesh_set_arrays`, `mesh_set_primitive`, `mesh_copy`, `mesh_append`, `mesh_transform`, `mesh_compact`, `mesh_fill_triangles` | OBJECT |
| Mesh read | `mesh_info`, `mesh_check`, `mesh_export_counts`, `mesh_export` | READ |
| Spatial | `spatial_create`, `spatial_destroy`, `spatial_build`, `query_range` | MAIN, MAIN, OBJECT, RANGE |
| Solids (B) | `op_boolean`, `op_self_union`, `op_plane_cut`, `op_fill_holes`, `op_weld`, `op_orient`, `op_components`, `op_extract`, `op_convex_hull` | OBJECT |
| Surface (C) | `op_simplify`, `op_remesh`, `op_normals`, `op_tangents`, `op_unwrap`, `op_pack_uvs` | OBJECT |
| Voxel (B) | `op_marching_cubes`, `op_solidify`, `op_morphology`, `op_sdf` | OBJECT |

### 5.2 Rules that shape every operation

- **Options struct + exec.** Every op is `(ctx, const opts*, const ages_geom_exec*)`. A zero-filled options struct means UE's defaults. Default-on booleans are `NO_*` flags. Distances are host units and angles are degrees.
- **Transactional.** Outputs change only on success. When the output is the input (in-place ops), the op works on a copy and swaps on success; that costs memory, and is documented.
- **Errors.** `AGES_ERR_INVALID_ARG` (bad options), `AGES_ERR_INVALID_HANDLE`, `AGES_ERR_STATE` (missing layer, stale spatial), `AGES_ERR_OUT_OF_MEMORY`, `AGES_GEOM_ERR_CANCELLED`, `AGES_GEOM_ERR_FAILED` (the algorithm returned false: degenerate hull, a boolean whose cut failed), `AGES_GEOM_ERR_TOO_LARGE`. `AGES_GEOM_PARTIAL` (+1) = success with warnings. Ported `check()` failures inside an op are turned into `AGES_ERR_INTERNAL` where control flow allows, and are always logged. **No input may crash the library**; B's fuzzers enforce this for the booleans (brief risk).
- **Report.** `exec.report` gets warning bits and op-specific counts (documented on each struct).
- **Cancel and progress.** The op polls `*exec.cancel` at UE's existing `Cancelled()` sites (between phases, per N items) and writes progress from `FProgressCancel` scopes. The host may poll `*progress` from any thread.

### 5.3 Versioning

API 1.0 = this header. Minor versions append table entries and struct fields; layouts never move. Enum values a build does not implement return `AGES_ERR_UNSUPPORTED` (none in 1.0). `desc->query` keys: `max_uv_layers`, `max_vertices`, `max_triangles`, `max_meshes`, `max_grid_cells`, `has_eigen` (1), `has_xatlas` (1), `mesh_count`, `state_bytes_estimate`.

---

## 6. Threading

### 6.1 Classes

MAIN, READ and RANGE as in ARCHITECTURE §4, plus **OBJECT** (header comment): reads its input objects and writes its output objects. It is concurrent with READ, RANGE and other OBJECT calls when no object written by one call is read or written by another. It is never concurrent with MAIN.
- **Why.** Geometry operations take milliseconds to seconds. Making them MAIN would block every other call into the system, including the queries of other meshes. Making them RANGE is meaningless: one boolean is one item.
- **What the library guarantees.** OBJECT calls never touch shared mutable state. The handle pool is only read (it is written only by MAIN), and per-mesh caches are owned by the written object.
- **The host's job.** It must not run two calls that conflict on an object. The Unity binding tracks this per `AgesMesh` (§9.3).

### 6.2 Parallelism inside a call (`parallel_for`)

UE geometry calls `ParallelFor` at about 40 sites (normals, tangents, boolean classification, quadric init, remesher smoothing and projection, SDF, marching cubes). The ABI already has `ages_host_api.parallel_for` ("optional fan-out for offline/editor work; may run serially"). So **no ABI addition is needed**. The design:
- portcore's `ParallelFor(n, body)` runs **serially** unless at least one call with `AGES_GEOM_EXEC_PARALLEL` is in flight (an atomic counter, raised and lowered by the OBJECT entry). Then it calls `host->parallel_for` with **fixed chunks** whose boundaries depend on `n` alone (for example `max(1024, ceil(n / 64))` items; the port pins the formula), never on `worker_count`.
- Ported loops have no route to their call's exec, and `thread_local` is banned, so the library cannot tell which concurrent call a loop belongs to. It does not need to: results never depend on the split (§6.3). **The host decides where fan-out is safe:** its `parallel_for` must run serially when called from a thread that cannot wait on workers (Unity: inside a job) or from inside another `parallel_for` body. Unity's implementation checks `JobsUtility.IsExecutingJob` and a nesting counter.
- Unity sets PARALLEL only for main-thread editor tools. Runtime calls inside jobs stay serial by the rule above, even when an editor op happens to be in flight.
- **Proposed clarification** to ARCHITECTURE §4 and the `ages_abi.h` comment, wording only, exact diff in §13.1.

### 6.3 Determinism (contract: same bits, serial or parallel, any worker count)

- **Order-safe sites** write per-index outputs only, which covers most of them. Reductions (`ParallelTransformReduce`, accumulated bounds and sums) combine chunk results **in chunk order**.
- **Order-dependent sites** must be adapted or forced serial:
  - `MarchingCubes` parallel vertex append (per-chunk buffers, merged in order);
  - `SparseNarrowBandMeshSDF`'s locked block allocation (allocate blocks in a serial pre-pass, then fill in parallel);
  - `UVSpaceAllocator`/`UVPacking` async tasks;
  - any `TSet` iteration feeding output order (portcore's `TSet` iterates in insertion order, never hash order).
  Every `ParallelFor` site has a recorded verdict (in working notes that are not published).
- **Test:** each op's ctest runs serial and with a 4-thread fake host `parallel_for`, and compares export bytes.
- **Flags:** no fast-math, `-ffp-contract=off`, deterministic `dmath` where trig matters. UE uses `FMath::Sqrt`, `Atan2` and `Acos`; portcore maps them to libm `sqrt` (IEEE, exact) and to `ages::dmath` for the transcendental ones.
- `AGES_CAP_DETERMINISTIC` is set only after the Linux/Windows comparison (ARCHITECTURE §4).

### 6.4 RANGE and memory

`query_range` never allocates and never calls back. The AABB and winding traversals are recursive (stack) or use portcore's fixed inline stack (depth ≤ 64; the tree is built with leaf size 3 and a depth bound). The fast-winding tree precomputes its expansions at `spatial_build`. Each item writes only `output[i]`.

---

## 7. Hot-swap and state

| Chunk | Flags | Content |
|---|---|---|
| `GCFG` v1 | required | `ages_geom_config` |
| `GMHP` v1 | required | the mesh handle pool (`HandlePool::save`, free list included) |
| `GMSH` v1 | required | one per mesh, in id order. Handle id, user, change stamp. Raw arrays, not compacted, so every id survives: vertices (double ×3) + ref counts, triangles + ref counts + triangle edges, edges + ref counts, vertex-edge small-list-set buffers, triangle groups. Then each overlay: elements (float), parent vertices, element triangles, element ref counts. Material ids. The layer counts and flags lead the chunk. All little-endian, 8-aligned. |
| `GSHP` v1 | required | the spatial handle pool |
| `GSPA` v1 | required | one per spatial: handle id, mesh id, flags, a built bit. **Trees are not saved**; `state_load` rebuilds built spatials from the loaded mesh (MAIN, may take time; the editor-only swap accepts that). |

- `state_load` validates every count and index against the chunk size before touching memory. The blob is untrusted and fuzzed: our `fuzz_state` runs 100k mutations.
- Save → load → save must be byte-identical, and an op after a swap must equal the op without the swap, bit for bit (`swaptest geom`).
- **Size:** the blob is about the mesh memory (≈120 bytes per triangle with 2 UV layers and normals). A 1M-triangle editor mesh means about 120 MB for a moment, in the editor only. The query key `state_bytes_estimate` lets the binding warn.
- **In-flight OBJECT calls** must finish before a swap (ARCHITECTURE §3 step 2). The Unity binding defers the swap while geom work is in flight instead of blocking (§9.3, request in §13.4).

---

## 8. Conventions, axes and units

### 8.1 Facing and barycentrics

- UE's dynamic mesh treats `cross(c−a, b−a)` as the outward normal (`VectorUtil::Normal` reverses the cross product "for UE's left-handed system"; `TriSolidAngle` uses −2). Unity (LH, CW), OpenGL and Godot (RH, CCW) all have outward = `cross(b−a, c−a)`, which is `AGES_GEOM_FACING_AB_AC`, the default.
- The library **keeps UE's internal convention unchanged** (no edits in 110k lines) and converts at the boundary. It swaps b↔c on import, export, extract, primitives and convex-hull outputs. Hit barycentrics are reported per host vertex (`bary_b`, `bary_c`); normals are facing directions, so they are not flipped.
- A host with `FACING_AC_AB` gets no swap.

### 8.2 Units

- Geometry is unit-free. Every distance in the options is in host units, and **"0 = default"** defaults are relative where UE's are absolute centimetre-scale constants:
  - remesh target = mean input edge length;
  - solidify cell = bounds / 64;
  - `extend_bounds` = one cell;
  - morphology grid = distance / 4;
  - SDF narrow band = 3 cells.
- UE's tiny tolerances (`FMathf::ZeroTolerance` 1e-6, plane tolerance 1e-5) are kept as UE's values. They are near-machine-epsilon snaps for typical game scales (metres or centimetres) and are exposed in the options.
- **Grep gate:** a numeric literal in a ported file that is used as a distance and that the port changed is marked `// AGES-UNITS: <reason>`. `scripts/check_geom_units.sh` lists unmarked changes in review, not as a hard fail.

### 8.3 Up axis (primitives only)

UE generators build in X-forward, Y-right, Z-up. `mesh_set_primitive` maps UE X → `space.forward`, Y → `space.right`, Z → `space.up`. The library computes the determinant of that basis change. When it is negative, as for a right-handed host, it reverses triangle orientation (`MeshTransforms::ApplyTransform`'s mirror path), so primitives are always outward-facing for the host. The `space_invariance` ctest builds every primitive in a UE-like Z-up LH space, a Unity-like Y-up LH space and a Godot-like Y-up RH space, and checks volume, outwardness and orientation of the up axis.

### 8.4 UV origin

Only UVs the library creates are affected: primitives, box projection, cap UVs, and atlas/patch output, which is normalised to [0, 1] either way. With `UV_ORIGIN_BOTTOM_LEFT`, generated v becomes 1 − v. Host UVs are never touched. Tangents (MikkT) use the UVs as given, which matches Unity's own importer.

### 8.5 Handedness, UV limits and simplify error (as built )

- **Handedness is not declared.** Generated charts follow UE's generators (v down, then 1 − v for a bottom-left origin), so they read unmirrored on a left-handed host and mirrored on a right-handed one. A right-handed host that cares negates u afterwards; a config flag can come in a later minor version.
- **Unpacked charts are in mesh units.** `AGES_GEOM_UNWRAP_NO_PACK` with ATLAS scales by the atlas's texels per unit, and with PATCHES by the mesh extent, so the result is in the mesh's units, not [0, 1].
- **Input UVs beyond ±1e6** (or not finite) are refused with `AGES_GEOM_ERR_FAILED` by unwrap (when it reads them) and pack: the packers overflow past that.
- **`max_error`** is a distance. It is squared for the quadric (`SimplifyToMaxError`), and, because the quadric error is area weighted, it is also applied as a geometric distance limit against the input surface (`FMeshProjectionTarget`, which is why `ProjectionTargets` was ported; it is in `port-files.tsv`).

---

## 9. Unity binding (`com.twest.ages.geom`, namespace `Ages.Geometry`)

The package depends on `com.twest.ages` (`SystemHandle<TApi>`, loader, host services, hot-swap). Generated code goes in `Runtime/Generated/AgesGeom.g.cs`. The package loads a EULA-covered binary, so it carries the §1a notices and `LICENSE-UnrealEngine-EULA.md`. Our C# is published as source (EULA §4). There is no `EpicDerived/` folder, because no C# is ported. Menus live under `Tools/AGES/Geometry Processing/…`.

### 9.1 Runtime API

- **`AgesMesh : IDisposable`** wraps a handle (`mesh_create(user = owner tag)`).
  - `AgesMesh.FromMesh(Mesh, ImportOptions)`. **Zero-copy** through `Mesh.AcquireReadOnlyMeshData`: when the position, normal, tangent, colour and UV streams are float32, their `NativeArray` pointers and strides go straight into `ages_cview`s. Other formats (UNorm8 colours, half UVs) are converted into temporary `NativeArray`s. UInt16 indices are passed as `INDEX_U16`. Material ids come from the submesh index per triangle.
  - `ToMesh(Mesh target, ExportOptions)` uses `Mesh.AllocateWritableMeshData`. It sets `SetVertexBufferParams` (float32 streams), `SetIndexBufferParams` (UInt32, or UInt16 when it fits), and `SetSubMesh` from the submesh view (`EXPORT_BY_MATERIAL`), then `ApplyAndDisposeWritableMeshData` and `RecalculateBounds`. It writes straight into the mesh data arrays (`GetVertexData<T>` pointers as `ages_view`s).
  - `Info`, `Check(selfIntersections)`, `Transform`, `Append`, `Copy`.
- **`AgesSpatial : IDisposable`**: `Build()`. Batch queries take `NativeArray<AgesGeomRay>` → `NativeArray<AgesGeomRayHit>` (plus closest point and winding). `ScheduleQueries(...)` is a Burst `IJobParallelFor` calling `query_range` through the `SharedStatic` table (spike 0 of fs-C decides Burst vs plain jobs).
- **`AgesGeometry` (static)** mirrors every op with C# option structs (the generated ones plus builders with UE's defaults filled in). Each op exists as:
  - a **sync** form, for edit mode and small runtime meshes;
  - an **async** form: `GeometryOp Run(...)`, which schedules an `IJob` that calls the OBJECT function serially. It returns a `GeometryOp` with `JobHandle`, `Progress`, `Cancel()` and `Report`. The job holds an object lock (below).
- **Object locks.** Each `AgesMesh` has a small reader/writer counter on the main thread. Scheduling an op registers its inputs as readers and its outputs as writers, and chains `JobHandle` dependencies so conflicting ops run in order (the OBJECT rule of §6.1). Calling `Dispose`/`mesh_destroy` while the mesh is in use completes the dependency first.

### 9.2 Components (runtime)

- **`AgesMeshSource`** keeps an `AgesMesh` in sync with a `MeshFilter`. It re-imports when the source mesh changes and writes results back to a runtime `Mesh` (optionally also the `MeshCollider`).
- **`AgesSlicer`** (destruction demo, later a building block for `destruct`): `Slice(Plane)` cuts with `op_plane_cut` and the other side, and spawns the second half as a new GameObject. It assigns convex `MeshCollider`s from `op_convex_hull(max_vertices = 255)`, as PhysX requires ≤ 255 polygons, and copies `Rigidbody` mass by volume (`mesh_check.volume`).
- **`AgesBooleanBrush`**: a runtime CSG brush (sphere or box) that subtracts from or adds to a target `AgesMeshSource` when triggered. It runs async and swaps the mesh when the job completes.

### 9.3 Hot-swap and domain reload

- **Swap.** The geom package registers its in-flight op count with the core `HotSwap`, which **defers the swap** to a later frame while any geom work runs. This needs a small hook in `com.twest.ages` (§13.4). The other path, completing the jobs at the frame boundary, can stall for seconds.
- **Domain reload.** Managed `AgesMesh` wrappers die without `Dispose`. At startup the binding calls `mesh_list` and destroys every mesh whose `user` carries the previous session's transient owner tag. Components rebuild their meshes from their serialized `Mesh` (`OnEnable`). Editor-tool meshes use a separate tag, and the Geometry Tools window re-adopts them.

### 9.4 ScriptableObjects

- **`GeometryRecipe`**: an ordered list of steps (`[SerializeReference]`, one class per op: Simplify, Remesh, RecomputeNormals, Tangents, Unwrap, Pack, FillHoles, Weld, Orient, Solidify, Morphology, ConvexHull) with each op's options. Used by the window, the import pipeline, PCG later, and the `GenerateLODs` helper.
- **`GeometryImportRules`** (one per project, under `ProjectSettings`-style `Assets/Settings`): folder or label patterns → recipe, applied on model import (§9.6).

### 9.5 Editor tools

- **Geometry Tools window** (`Tools/AGES/Geometry Processing/Tools`, UI Toolkit) acts on the selection:
  - boolean (two objects, mode, live preview);
  - self-union, plane cut (SceneView plane handle, keep side, cap mode);
  - fill holes, weld, orient;
  - simplify (target %, triangles, error; quadric; preserve boundaries);
  - remesh (edge length slider);
  - normals (split angle), tangents;
  - unwrap (method, channel, packing) with a checker-texture preview;
  - convex hull, voxel wrap and offset.
  Ops run async with a cancellable progress bar fed by `exec.progress`. **Apply** writes a new `.asset` mesh, or replaces the mesh with Undo support. **Bake recipe** saves the current op chain as a `GeometryRecipe`.
- **Mesh Report** panel (from `mesh_check` + `mesh_info`): open edges, bowties, degenerate triangles, components, self-intersections (on demand), volume and area. A "Highlight" toggle draws boundary loops and bad triangles as SceneView gizmos (from `export SOURCE_IDS` + check data).
- **LOD Generator** (`Tools/AGES/Geometry Processing/Generate LODs`): builds `LODGroup` levels from simplify targets, with an optional remesh first.
- **Lightmap UV** helper: unwraps into UV1 with ATLAS plus packing at the lightmap resolution. This is an alternative to Unity's "Generate Lightmap UVs" for meshes that fail it.

### 9.6 Import pipeline

A `GeometryPostprocessor : AssetPostprocessor` runs in `OnPostprocessModel`. For each mesh of a model that matches a `GeometryImportRules` entry, it imports into an `AgesMesh`, runs the recipe, and writes back into the imported `Mesh`. Typical uses are weld + fill holes + recompute tangents, auto LODs, and lightmap UVs. Results are deterministic, so re-imports and the cache server are stable. Recipe failures log the op's report on the asset and leave the mesh unchanged.

### 9.7 Test sample (`Assets/AgesSamples/Geometry/`, like the village sample)

All content is procedural (primitives plus noise displacement), so nothing third-party ships:
1. **Boolean playground:** two primitives with transform handles, live union, difference and intersect in play mode (async), plus a wireframe view of the cut edges.
2. **Slicer:** drag a plane across stacked rigidbody shapes. Each piece gets a convex hull collider and keeps falling. A counter shows pieces and ms per slice.
3. **LODs:** a 200k-triangle displaced sphere simplified to 50/25/10/2% into a `LODGroup`, showing triangle counts and the max error from the report.
4. **UV and tangents:** atlas vs patches vs box unwrap on a "rock", with a checker material and a normal-mapped material.
5. **Voxel:** a self-intersecting stack of primitives solidified (voxel wrap), then dilated/contracted.

**Batch validators** (`Ages.Geometry.Tests.Validate*`, run with `<Unity> -batchmode -executeMethod …`, logging `AGES-PASS`/`AGES-FAIL`):
- Mesh → `AgesMesh` → Mesh round trip (counts, attributes, submeshes, bit-equal positions);
- boolean difference of two spheres within 1% of the analytic volume;
- slice of a cube gives two closed meshes whose volumes sum to the original;
- `query_range` ray hits agree with `Physics.Raycast` on a `MeshCollider` within 1e-4;
- simplify reaches its target;
- steady-state queries make no GC allocation (`GC.GetAllocatedBytesForCurrentThread`);
- a hot-swap in the middle of the playground keeps every handle valid.

---

## 10. Tests

### 10.1 Native (ctest per system, plus `ages_host_cli` scenarios)

- **A:**
  - `portcore` unit tests (containers vs reference, sort stability, function refs, cxxabi stubs linked and `nm`-clean);
  - `test_mesh` (`CheckValidity` after random edit sequences of split, flip, collapse and poke; compact);
  - `test_import_export` (round trip; weld; non-manifold split; u16 indices; strides);
  - `test_aabb` (ray, closest point and winding vs brute force on 1k random queries over primitives and a noisy sphere);
  - `test_primitives` (closed, outward, volume vs analytic);
  - `test_state` (byte-identical round trip);
  - `fuzz_import` and `fuzz_state` (100k mutations each);
  - `space_invariance` (§8.3);
  - `test_parallel` (fake 4-thread host: identical bytes).
- **B:**
  - boolean: volume identities on primitives (|A∪B| + |A∩B| = |A| + |B| within 1e-3 relative); closed in → closed out; 10k fuzzed random-transform pairs plus degenerate inputs (coplanar faces, shared vertices, open meshes) → no crash, valid mesh or an error;
  - plane cut: both sides closed, volumes sum;
  - hole fill: closed after;
  - weld: cracks merged;
  - orient: an inside-out sphere becomes outward;
  - hull vs brute-force support points;
  - marching cubes on an analytic sphere SDF: closed, Hausdorff < cell;
  - solidify and morphology volume trends.
- **C:**
  - simplify: reaches targets; error report vs measured Hausdorff; seams kept when constrained;
  - remesh: edge lengths within [0.66, 1.33]·target for 90% of edges;
  - normals vs analytic on a sphere;
  - MikkT tangents equal reference `mikktspace.c` output on the same input;
  - unwrap: no overlapping charts (rasterised check) and all UVs in [0, 1] after pack;
  - conformal: angle distortion bound on a disc.
- **All:**
  - `swaptest geom` (scenario `native/hosts/cli/scenarios_geom.c`: primitives → boolean → cut → simplify → queries, with swaps every N steps; the trace folds mesh info, export hashes and query results);
  - `readelf -d` NEEDED = libc and libm only, and the Windows DLL imports only system DLLs;
  - `check_unloadable.sh`;
  - the serial-vs-parallel byte comparison per op.

### 10.2 Cross-OS

When Windows is available, run the scenario on the MinGW build and compare blobs and export hashes before setting `AGES_CAP_DETERMINISTIC`. Exact predicates and double arithmetic are IEEE on both; the risk is libm differences in `atan2`/`acos`, which is why the transcendental functions go through `dmath`.

---

## 11. Licence, names and records

### 11.1 Folders

- **EULA-only:** derived code lives only in `native/systems/geom/epic/`. Each file starts with the §1a header (5.9.0, the tag and commit, and the original path) above Epic's untouched first line(s), including the 5.9 line "Use of this file is governed by the Unreal Engine End User License Agreement…".
- **Our own code (MIT):** `native/portcore/`, `src/`, tests, the contract, the C# and the scripts. Nothing outside `epic/` includes an `epic/` header, except geom's own `src/` glue, as for other systems. portcore never includes Epic code.

### 11.2 Third party

| Lib | Licence | Use | How |
|---|---|---|---|
| Eigen 3.4.0 (gitlab.com/libeigen/eigen, tag 3.4.0) | MPL-2.0 (**owner: allowed, kept unmodified**) | attribute-quadric V2 LDLT, conformal/spectral UV solvers | `native/third_party/eigen/` with `COPYING.MPL2`, a README and a NOTICE.md entry. Compiled with `EIGEN_MPL2_ONLY` (refuses the few LGPL files), `EIGEN_NO_DEBUG` and `-fno-exceptions`. **Spike:** check that it links under `-nostdlib++ -z defs` with the portcore stubs, and that `nm -u` shows no `std::` symbols. Eigen's dynamic matrices use libc `malloc` through `aligned_malloc` (allowed NEEDED). That memory is freed before the call returns but **bypasses the host allocator's accounting**: a documented exception. If `EIGEN_MALLOC`-style hooks prove to exist in 3.4, use them instead. |
| xatlas (github.com/jpcy/xatlas, pinned commit) | MIT | chart unwrap and packing | Vendored upstream with LICENSE, `XA_MULTITHREADED 0`, `xatlas::SetAlloc` → host allocator. Diff it against UE's copy (5.9 `ThirdParty/xatlas`); if Epic changed behaviour we rely on, record it and decide. |
| MikkTSpace (github.com/mmikk/MikkTSpace, pinned commit) | zlib-style | tangents | Vendored upstream. UE's `Engine/Source/ThirdParty/MikkTSpace` is not used. |
| Shewchuk predicates | Public domain, adapted by Epic | exact predicates | Ported as UE's copy, in `epic/`, with both notices (above). |
| geometry3Sharp / geometry3cpp (Ryan Schmidt; `.tps` in GeometryCore) | Boost | Origin of much of GeometryCore ("Port of geometry3cpp DMesh3") | Not vendored. We port Epic's 5.9 versions; the `.tps` is recorded in SOURCES.md. |
| GTEngine (`.tps`) | Boost | Not used (only `MinVolumeBox3`/`MinVolumeSphere3`) | — |
| Clipper2 | Boost | **Not used** (STL, exceptions) | — |
| fTetWild | MPL-2.0 (allowed) | **Not in 1.0** (tet meshing is for `flesh`). UE's copy is modified by Epic, so a future port must vendor upstream unmodified per the project's third-party rule, or treat Epic's changes as EULA code. Decide then. | — |
| Intel TBB | Apache-2.0 | Not used (UE links it for `ParallelFor`; we use the host's `parallel_for`) | — |

### 11.3 Names

- No Epic product names in package, namespace, class, file or UI names: Unreal, Geometry Script, Modeling Mode and Nanite, as well as Chaos, Fortnite and the like. Our names are generic: geometry, mesh, boolean, plane cut, voxel wrap, remesh, recipe.
- Ported internal class names keep Epic's spelling (§0.3). They are not product names and never appear in the API, C# or UI.
- UE's `UObject/Fortnite*ObjectVersion.h` includes are removed with the serialisation code.

### 11.4 SOURCES.md

Each track appends its ported files (UE path, 5.9.0 / tag / commit, what changed), its vendored third party (URL, tag or commit, licence), and any extra UE file it read. `port-files.tsv` is the planned list; tracks may add files the closure missed (record them) or drop ones they cut (say why).

---

## 13. Proposed changes outside this system (for the shared code)

### 13.1 ARCHITECTURE §4 and `ages_abi.h` (wording only; no ABI change)

```diff
--- docs/ARCHITECTURE.md §4
 - **Libraries own no threads.** Each system API marks every function:
   - **MAIN**: create/destroy, config, commit. Never concurrent with any other call into that system.
   - **RANGE**: job-safe over a disjoint index range. Read-only on shared data; writes only to its own range and to the caller's output view.
   - **READ**: concurrent with other READ and RANGE calls.
+  - **OBJECT** (optional, for systems whose work is per object, e.g. `geom`): reads the objects it names as inputs and writes
+    the objects it names as outputs. Concurrent with READ, RANGE and other OBJECT calls when no object written by one call is
+    read or written by another; never concurrent with MAIN. The binding enforces the object rule (per-object job dependencies).
+  - An OBJECT or MAIN call may fan out through `host->parallel_for` when a caller opted in (e.g. `AGES_GEOM_EXEC_PARALLEL`).
+    The host's `parallel_for` must run serially when called from a thread that cannot wait on workers (inside a job) or from
+    inside another `parallel_for` body. Results must not depend on whether or how the work was split.
--- native/include/ages/ages_abi.h (comment on parallel_for)
-    /* Optional fan-out for offline/editor work. May run serially on the calling
-     * thread. Per-frame work does not use this: the host schedules the library's
-     * batch entry points itself (docs/ARCHITECTURE.md section 4). */
+    /* Optional fan-out for offline/editor work and for OBJECT/MAIN calls whose
+     * caller opted in. May run serially on the calling thread. Per-frame batch
+     * work does not use this: the host schedules the library's RANGE entry points
+     * itself (docs/ARCHITECTURE.md section 4). Must run serially when called
+     * from a job or from inside another parallel_for fn. Results never depend
+     * on the split. */
```
**Why:** about 40 parallel sites in ported geometry code. The opt-in lets editor tools use every core; the host-side serial rule keeps calls inside jobs safe without thread-locals in the library. The existing callback already covers it; the proposed "parallel_for in the plugin context" ABI addition is not needed.

### 13.2 System-specific result codes

```diff
--- native/include/ages/ages_abi.h (results)
 #define AGES_ERR_INTERNAL        -11  /* a bug in the library; details logged */
+/* -100 .. -199 are system-specific failure codes, defined in each system header. */
```
**Why:** geom needs "cancelled", "algorithm failed on this input" and "too large", which are not generic. Today the header only says that positive values are informational.

### 13.3 `scripts/gen_bindings.py` (owned by fs-C)

```diff
-SYSTEMS = {"sobj": ("smartobjects", "Ages.SmartObjects"), "hsm": ("hsm", "Ages.Hsm"), "vsm": ("shadows", "Ages.Shadows")}
+SYSTEMS = {"geom": ("geom", "Ages.Geometry"), "sobj": ("smartobjects", "Ages.SmartObjects"), "hsm": ("hsm", "Ages.Hsm"), "vsm": ("shadows", "Ages.Shadows")}
```
**Why:** without the entry the generator would not know the namespace. On main the map gives `"geom": ("geom", "Ages.Geometry")`, so the package is `com.twest.ages.geom`. Tested in a scratch copy: 61 structs, and the layout dump compiles and runs.

### 13.4 `com.twest.ages` (fs-C): defer a swap while non-job work is in flight; serial `parallel_for` in jobs

Add `SystemHandle.BeginWork()` / `EndWork()` (an interlocked counter). `HotSwap` skips the swap this frame, and retries the next, while the counter is nonzero, and logs "deferred (n ops in flight)" after 5 s. **Why:** geom ops run for seconds in editor `Task`s and jobs, and blocking the frame boundary on them stalls the editor.

Also: the binding's `host.parallel_for` runs `fn` serially on the calling thread when `JobsUtility.IsExecutingJob` is true or when called from inside another `parallel_for` body (a nesting counter), per the §13.1 wording. **Why:** §6.2; a job must never wait on other jobs.

### 13.5 `scripts/test_native.sh` (fs-A)

Run `native/tests/headers/check_geom_headers.sh`. (`swaptest geom` needs no change: the script already runs it for every `libages_<sys>.so`, and CMake registers `scenarios_geom.c` by name.)

---

## 14. Risks and decisions

**Decisions needed:**
1. **Shared `native/portcore/`** for every system that ports GeometryCore/Chaos-style code (`geom` now; `phys`, `destruct`, `sdf`, PCG soon). The alternative, a private copy per system, duplicates about 4k lines and diverges. Recommendation: shared, with geom owning it and other systems sending changes through review.
2. **Keep Epic's internal class names in ported geometry code** (§0.3), unlike the animation tracks' renaming. Recommendation: allow it for large minimal-diff ports; internal names never reach the API, C# or UI.
3. **OBJECT threading class and the system error-code range** (§13.1, §13.2).
4. **Eigen's internal `malloc`** bypassing host-allocator accounting (§11.2). Recommendation: accept it, documented, unless the test finds a clean hook.

**Risks:**
- **Port volume (≈110k lines) and portcore fidelity.** The Core subset must behave like UE's: `TArray` growth, `RemoveAtSwap` order, `TSet` iteration order and `FMath` rounding all influence outputs. Mitigations: portcore's unit tests pin UE semantics from UE's documented behaviour, and A's first milestone is the dynamic mesh passing `CheckValidity` fuzzing.
- **Robustness of booleans on bad input.** Fuzzing, transactional outputs, and `check()` → error instead of a crash. Non-closed inputs give `WARN_INPUT_NOT_CLOSED`, not failure.
- **Determinism** across serial and parallel runs and across OSes (§6.3, §10.2). The order-dependent parallel sites are named and tested.
- **It is the critical path.** B and C start on code that only needs portcore + math (Delaunay2, CDT, predicates users, ConvexHull3, QuadricError, UVPacking's packer, the Eigen spike, the xatlas/MikkT vendoring) while A finishes the mesh core.
- **Hidden heavy dependencies** found by the closure and cut: intrinsic triangulation (6k), `GroupTopology`, `DynamicMeshChangeTracker`, Clipper2, the smooth hole filler's stack. Any further one found is raised before porting it.
- **State blob size** for big meshes (§7); the editor only.
- **Unity binding timing:** We depend (still being built) and on the §13.3/§13.4 changes.
- **Patents:** no geometry-processing patents were flagged in SCOPE-ALL. The general EULA point (no patent licence) still applies before shipping (SCOPE-ALL §2.1).

---
