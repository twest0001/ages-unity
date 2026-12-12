# Virtual Geometry for URP: design

AGES's own original implementation of cluster-based virtualized geometry (a technique Epic also ships in its own engine) for Unity 6000.7 URP, built from the public sources in [SOURCES.md](SOURCES.md). It contains no Unreal Engine code. Package `com.twest.virtualgeometry`, namespace `VirtualGeometry`, prefix `VG`.

The core idea: split a dense mesh into small triangle clusters, then build coarser and coarser versions in a DAG where every coarser cluster records how wrong it is. At runtime, the GPU picks a cut through that DAG per instance so that the on-screen error stays below about one pixel. Only the clusters that survive culling get rasterised, into a 64-bit visibility buffer: small triangles in a compute rasteriser, large ones on the hardware path. A full-screen pass then shades the visibility buffer into URP's colour and depth.

## 1. Offline build (Editor)

Input is a Unity `Mesh` (all submeshes). Output is a `VGMeshAsset` (`Runtime/Contracts/VGMeshAsset.cs`).

1. **Weld and prepare.** Merge vertices by position so the simplifier sees real topology, keeping attributes (position, normal, UV0, tangent). Build each submesh separately (a cluster never mixes materials; `info.materialSlot` = submesh index), and lock vertices shared by several submeshes. Tangents come from the source mesh, or from `meshopt_generateTangents` when it has UVs but none (`VGBuildSettings.tangents`).
2. **Level 0 clusters.** Split the triangles into clusters of up to **128 triangles / 128 vertices** that are spatially compact (small bounds, few boundary edges). These are the leaves: `lodError = 0`, `lodSphere` = own bounding sphere.
3. **Repeat until one group remains, or no progress is made:**
   - **Group** the current level's clusters into groups of about 8 (4 to 32) that share many boundary edges, using a graph partition over cluster adjacency weighted by shared-edge count.
   - **Merge and simplify** each group's triangles to about 50% using quadric error simplification (Garland and Heckbert), with the **group's outer boundary locked**. The inner edges between the group's clusters are free to collapse. Locking the boundary is what keeps neighbouring groups crack-free whichever LOD each one picks.
   - **Error and bounds of the group:** `groupError = max(simplifierError, max child lodError)`; `groupSphere` = a sphere enclosing all child `lodSphere`s. Taking the max and enclosing makes both **monotonic** up the DAG.
   - **Re-split** the simplified triangles into new clusters (≤128/≤128). Each new cluster gets `lodSphere = groupSphere`, `lodError = groupError`, `groupIndex = group id`, `lodLevel = level + 1`. Each consumed child gets `parentLodSphere = groupSphere`, `parentLodError = groupError`.
   - If a group can't simplify meaningfully (the result is above about 85% of the input), first retry it with collapses allowed across attribute seams and removal of tiny disconnected parts (`meshopt_SimplifyPermissive | meshopt_SimplifyPrune`, `VGBuildSettings.simplifyAcrossSeams`). Meshes whose normals are split at every vertex (faceted exports, such as the showcase's jungle parts) need this: every edge is a seam, so without it nothing collapses, the DAG stops at LOD 0 and a far instance draws all of its leaf clusters. **UV seams keep their topology in the retry:** every vertex at a position whose vertices carry different UVs is tagged `meshopt_SimplifyVertex_Protect`, so only normal seams collapse. A collapse across a UV seam stretches a triangle over two UV islands; on trim sheets and atlases that smears every coarse face into one wrong patch at a wrong scale (the showcase pyramid after the first version of this retry). `VGBuildSettings.collapseUvSeams` restores the unprotected collapse for meshes that need the LOD levels more than their texture. Pruning toward the builder's unlimited error ignores vertex locks, so a retry result that dropped a locked group-border vertex is redone without pruning. The group border stays locked either way. If the retry is stuck too, keep the clusters as they are and carry them into the next level's pool so they can be regrouped with other neighbours. If nothing at all makes progress, stop.
   - **Masked slots** (`VGBuildSettings.masked` / `maskedSlots`, for alpha-tested materials) simplify with open borders locked (`meshopt_SimplifyLockBorder`) and never prune. A leaf card is all border: collapsing along it shrinks the card to a sliver, which is where far foliage's single-pixel speckles came from, and pruning deletes whole cards. Coarse levels therefore keep LOD 0's alpha-tested coverage; card-only meshes stop at an early level (their far instances draw more clusters), while connected masked geometry still simplifies inside its outline.
4. **Roots:** clusters never consumed get `parentLodError = InfiniteError`, `parentLodSphere = lodSphere`. **Root chain:** while the last cluster left still has more than `VGBuildSettings.rootMinTriangles` triangles (default 16), it is simplified again on its own, so a far instance costs a tiny root instead of a full 128-triangle cluster (the scale test's tree: a 62-triangle root became a 14-triangle one).
5. **Culling order:** after encoding, clusters are stably sorted by `parentLodError` (then LOD level), so the clusters that can be selected at a given distance form one contiguous range (see "LOD range culling"). `VGMeshImporter` sorts on import too (importer version bumped, so existing `.vgeo` files reimport sorted without a rebuild).
6. **Encoding (v1):** per-cluster vertex copies (`VGVertex`, 32 B: float3 position, octahedral normal, float2 uv, octahedral tangent + flags word: has-tangent bit, bitangent-sign bit). Duplicating vertices on cluster borders makes each cluster self-contained, which is also what page streaming needs later. Triangles are 1 uint each, holding three 8-bit cluster-local indices. Files built before tangents have zero flags; the resolve then derives a tangent per triangle. *Later:* per-cluster quantised positions (offset + bit width), half UVs.
7. Also emit a `fallbackMesh` (a coarse cut as an ordinary `Mesh`) for the no-GPU-support path, and run `VGMeshAsset.Validate()`.

**LOD rule (contract, `VGLodMath` / `VGIsClusterSelected`).** Draw a cluster iff `projErr(lodSphere, lodError) <= T` and `projErr(parentLodSphere, parentLodError) > T`, where `projErr = error * lodScale / max(dist(camera, sphereCentre) - radius, near)`, `lodScale = 0.5 * viewportHeight * P[1,1]`, and T ≈ 1 px. Because of monotonicity, each instance gets exactly one consistent cut. Because all clusters of a group share their parent values, a group swaps as a whole, so there are no cracks. Each cluster decides independently, so this parallelises trivially.

## 2. Runtime

### Frame order (contract, `Runtime/Feature/VirtualGeometryRendererFeature.cs`)

Per camera, in two URP passes (`rasterEvent` and `resolveEvent` on the feature):

```
-- VG raster pass, AfterRenderingPrePasses --
Clear vis buffer                                         (C)
Main  cull: instances -> clusters, LOD cut, frustum,     (B)
            occlusion vs LAST frame's HZB
            -> SW list / HW list ; rejected-by-occlusion kept for Post
Main  raster: SW compute + HW indirect draw -> vis buffer (C)
Build HZB from vis-buffer depth                          (B)
Post  cull: re-test Main's occluded instances/clusters    (B)
            vs the NEW HZB -> more SW/HW entries
Post  raster                                              (C)
Build HZB again (kept as next frame's "last HZB")        (B)
Depth export into the prepass depth texture, if any      (C)
-- other passes may run here (shadow maps are done; a screen-space shadow projection goes here) --
-- VG resolve pass, BeforeRenderingOpaques --
Resolve: vis buffer -> URP colour + depth (SV_Depth)      (C)
```

Then URP draws ordinary opaques, which depth-test against VG depth. With "Depth Texture Mode: After Opaques" (set in `Assets/Settings/VG_URP_Renderer.asset`), the `_CameraDepthTexture` copy includes VG pixels.

### Between raster and resolve

Raster and resolve are separate passes so that work needing VG depth can run between them. What such a pass gets:

- **Vis buffer:** `frameData.Get<VGFrameData>().Context` has `VisBuffer` (depth in the high word, empty = 0), `ViewProj`, size. Declare it with `builder.UseBuffer`.
- **`_CameraDepthTexture`:** if some pass asked for depth early, URP fills it in a depth prepass that VG is not part of, and never copies depth again. VG then writes its depth into it right after raster (`VG Depth Export`; no cost otherwise). URP makes that texture a colour-format copy (`R32_SFloat`) when a depth-normals prepass or MSAA is in play, for instance whenever the shadows feature is on; VG then blends its depth into the copy (`VGDepthColorMax`/`VGDepthColorMin`), so passes that read depth (sky, clouds, screen-space effects) do not see VG surfaces as empty sky. VG is **not** in `_CameraNormalsTexture` yet.
- **Receiving shadows:** the resolve has the `_MAIN_LIGHT_SHADOWS_SCREEN` variant, so a pass that binds `_ScreenSpaceShadowmapTexture` and sets that keyword (as URP's screen-space shadows do) shadows VG surfaces like URP Lit ones.
- **Ordering:** use `AfterRenderingPrePasses` with the consumer's renderer feature listed after VG's (same-event passes run in enqueue order), or a later event. A pass enqueued from `beginCameraRendering` is queued *before* the features, so it needs `AfterRenderingPrePasses + 1`.

`VirtualGeometry.Raster.VGSplitValidation.Run` checks this with a stand-in screen-space shadow pass: VG surfaces are shadowed on the same pixels as ordinary meshes (620,428 vs 620,354 at 1920×1080).

### Instance and cluster culling

- **Instance cull** (one thread per instance, 2D dispatch so any instance count fits): frustum test of the world AABB, then occlusion against the previous HZB. Visible instances emit **cluster batches** `(instance, firstCluster, count ≤ 64)` into a private list. Instances that fail only the occlusion test go to an occluded-instance list for Post.
- **Cluster cull** (indirect dispatch, one 64-thread group per batch): apply the LOD rule, frustum-test the cluster AABB, then HZB-test it. Visible clusters are appended to `_VGSwClusters` or `_VGHwClusters` via `InterlockedAdd` on `_VGCounters`. **SW vs HW:** HW if the cluster crosses the near plane, or if its screen rect's larger side is above `swMaxExtentPx` (default 64), else SW. Occlusion-rejected clusters go to a private list for Post.
- **Finalize** (1 thread) after each phase: set range base and count, clamp to capacity, record the unclamped demand, and write `_VGArgs` (SW 2D dispatch, HW draw args). See "Scale and list overflow" for what happens when a list is full.
- **Instance sphere pre-test.** `VGScene` keeps a 16-byte world sphere per instance (`_VGInstanceSpheres`, around its world AABB). The instance cull tests it against the frustum before loading the 144-byte `VGInstance`, so off-screen instances cost one 16-byte read.
- **LOD range culling** (`VGSettings.lodRangeCulling`, on). Clusters are sorted by `parentLodError` (section 1), and `VGMeshInfo` (`_VGMeshInfo`, per mesh) holds `lodReach`, the farthest any LOD sphere reaches from the mesh bounds centre. From the instance's distance minus that reach (scaled by the transform's largest axis), the instance cull computes the smallest `parentLodError` that can still pass `projErr(parent) > T` anywhere in the mesh, binary-searches the first cluster above it, and emits batches only from there. Clusters before it can never be selected at this distance, so the result is identical; a far instance of a deep mesh now emits a handful of batches instead of every cluster of every level. Meshes not sorted (flag off in `VGMeshInfo`) fall back to the whole array.

### Scale and list overflow

- **Any instance count.** The instance cull, the cluster cull, the occluded re-tests, the SW raster and the HW triangle stats all dispatch in 2D (see "Indirect args" in section 4), so no count can pass the 65535-groups-per-dimension limit. Scene buffers grow by powers of two up to 1M elements and by 25% after that, and `_VGBatches` is capped at 64M entries (1 GiB). Batches that do not fit are skipped, counted and reported once, and never written out of bounds. `_VGSceneCounts` holds counts as floats, which are exact up to 16.7M instances.
- **When a visible-cluster list fills** (`VGSettings.handleListOverflow`, on by default), `Finalize` records how many clusters each list wanted (`_VGCounters` words 12 and 13; word 10 for the occluded list). Three things follow, in this order:
  1. **Grow.** Each view reads its counters back asynchronously once per frame (`VGCullingState.RequestFeedback`). While demand is above 90% of capacity, it asks for 1.5× the demand, up to `maxVisibleClustersBudget` (default 2M per list; 8 bytes per entry, 3 lists per view). Resizing the lists keeps last frame's HZB valid.
  2. **Coarser LOD.** An overflow pressure `p ≥ 1` (word 14) is kept on the GPU and updated in the view's last cull phase. Above 90% of capacity it rises by `sqrt(demand / (0.7 × capacity))`, because visible clusters scale with about 1/threshold². Below 50% it relaxes by at most 10% a frame. Up to `p = 8` the cluster cull uses `lodThresholdPx × p`, so Main and Post use the same cut and there are no cracks.
  3. **Skip the smallest instances.** Root clusters cannot get coarser. Past `p = 8`, instances whose bounding sphere is smaller than `0.5 × (p/8 − 1)` pixels are skipped, smallest and farthest first, while terrain and other large content always stay.
  A one-time warning names the view, the demand and the capacity. With handling off, what does not fit is dropped (the old behaviour, used by the culling validator's clamp check).
- Shadow cascades have their own lists and their own pressure. While a cascade is under pressure, its LOD cut can be coarser than the camera's.
- Each mesh still has at least one root per material slot, because a cluster never mixes materials. A far instance of a mesh with n slots costs at least n clusters.
- **Builder: seams.** Meshes exported with normals and UVs split at every face (the showcase's jungle parts) used to stop simplifying at LOD 0: every edge was an attribute seam, so a far tree cost every one of its leaf clusters. A group that cannot simplify is retried with `meshopt_SimplifyPermissive | Prune` (`VGBuildSettings.simplifyAcrossSeams`, on by default; group borders stay locked, so no cracks). The jungle part obj__T_E_36 had 1 level and 4,440 roots; rebuilt, it has 12 levels and 1 root (112 triangles). Existing .vgeo files must be rebuilt (forced) to get this.
- **Measured** (`VGScaleValidation`, Radeon 8060S, Vulkan, 1920×1080, lists at 256K for a short test): 5,000,001 instances, all of the visible ones above index 4,194,240, with no dispatch error. Far-field view 110 m above a 250,000-tree forest to the horizon:
  - Old builder with dropping lists: 262,806 clusters drawn of 2,375,918 wanted, 14.1M triangles, 14,766 trees drawn (17.8 clusters per far tree).
  - New builder with overflow handling: 139,731 drawn of 139,731 wanted, 8.66M triangles, 122,236 trees drawn (1.07 clusters per far tree), 12.7 ms per frame with shadows (editor wall time).
  - Stress (lists 32K, budget 64K): grows to the budget, pressure settles at 104 (LOD ×8, instances under 6 px skipped), 44,707 clusters, terrain complete.
  - VG GPU time on the test scene was unchanged (2.9–3.8 ms timestamps).
- **Measured, item 96** (`VGPerfBenchmark`, last step of `VGScaleValidation.RunAll`; Radeon 8060S, Vulkan, 1920×1080, the showcase's shadows: 200 m, 2 cascades, 2048, soft; Vulkan timestamps over 30 frames; full tables and captures in `docs/vg-perf/`). VG GPU time per frame, baseline → all changes on:
  - Showcase jungle parts (`JungleData.asset`: 80,000 nearest instances, VG threshold 2 px): authored camera 36.0 → 10.9 ms, pyramid view 91.1 → 23.3 ms, aerial 86.2 → 13.6 ms. Shadow raster was 90% of it (33.5 → 8.7 ms on the authored camera; 901,537 → 369,814 shadow clusters). Images differ from the baseline in 1.0% of pixels (mean 0.22/255): thin twigs lose some self-shadowing to the shadow LOD floor's bias.
  - Scale test far field with 4.75M off-screen instances (the earlier "12.7 ms per frame" case): 13.7 → 3.95 ms; without the filler 3.6 → 2.6 ms.
  - Test scene rocks: wide 7.8 → 4.4 ms, near 8.5 → 4.0 ms.
  - Per change: the instance sphere and LOD range culling cut the culls (aerial jungle camera cull 7.5 → 0.7 ms; far-field shadow cull 7.1 → 1.0 ms) with identical cluster lists; the shadow LOD floor removes 25–35% of shadow clusters; receiver culling removes most of the rest (jungle aerial 1.70M → 0.19M) with an identical image; chunked shadow draws cut the remaining shadow raster by 30–40%; the root chain more than halves the far field's triangles (8.66M → 3.70M; 0.7% of pixels differ, mean 0.18/255).
  - Timestamps vary by 10–20% between runs on this machine (shared and hot); compare columns of one run.

### HZB and two-pass occlusion

- HZB = an `R32_SFloat` mip chain of the **farthest** depth. Unity uses reversed Z on D3D12, Vulkan and Metal, so farthest means **min**. Mip 0 is half resolution, rounded down to a power of two. Built in compute from the depth word of `_VGVisBuffer` (empty pixels = 0 = far).
- Test: project the AABB with `_VGPrevViewProj` (Main) or `_VGViewProj` (Post), pick the mip where the rect covers ≤ 2×2 texels, and call it occluded iff the box's nearest depth < min of those texels.
- Correct by construction: a wrong "occluded" in Main is just deferred to Post, which tests against this frame's depth. A wrong "visible" only costs time. So reprojection may be approximate: v1 uses current instance transforms with the previous camera. With no history (`_VGSceneCounts.w == 0`), Main treats everything as visible.

### Rasterisation into the visibility buffer

- **Vis buffer:** `_VGVisBuffer`, a raw buffer with 8 bytes per pixel. High word = `asuint(depth)` (reversed Z, larger = nearer); low word = vis ID = `tri(7) | slot(24) << 7 | hwFlag << 31`. Written with a **64-bit atomic max**, which is both the depth test and the write. Clear to 0. Format in `ShaderLibrary/VGVisBuffer.hlsl`.
- **SW raster** (compute, one 128-thread group per cluster, indirect): each thread transforms one vertex into groupshared, then each thread sets up one triangle. It does back-face and small-triangle culling (no pixel centre covered), then a bounding-box scan with edge functions and perspective-correct depth, calling `VGVisBufferWrite` per covered pixel. Near-plane-crossing clusters never reach SW. Triangles above some pixel area could use a scanline loop; the SW/HW split keeps them rare.
- **HW raster** (`DrawProceduralIndirect`, non-indexed, `VG_MAX_CLUSTER_TRIANGLES*3` vertices × hwRangeCount instances): `SV_InstanceID` → HW slot (add `CntHwRangeBase` from `_VGCounters`; don't rely on startInstance). `SV_VertexID/3` → triangle, and triangles past the cluster's count are emitted degenerate. The pixel shader does the same 64-bit atomic into `_VGVisBuffer` (UAV) and outputs no colour. It is a RenderGraph raster pass with a dummy colour attachment at camera size (or depth read-only), `ColorMask 0`, `ZTest Always`, `Cull Back`, and the buffer bound via `UseBufferRandomAccess` (UAV index ≥ the number of colour targets).
- Both paths use `_VGViewProj` (render-into-texture GPU projection) and `VGNdcToPixel`, so they agree on **coverage exactly** and on depth **up to precision**: the hardware interpolates depth with less precision than the compute path, so the same triangle can differ by a few ULP (measured: identical coverage, 99.35% of pixels within 16 ULP, max relative difference 3.7e-4). The accepted tolerance is therefore **relative, ≤ 1e-3**, not ULP-based. This is harmless: neighbouring clusters at one LOD never overlap, so SW/HW depth differences can only decide ties between genuinely coplanar overlapping surfaces, and the Alternate split shows no holes or seams.

- **Facing (one rule everywhere).** By default back faces are culled, as by URP Lit with Render Face Front. `VGMaterial.flags` bit `VGConstants.MaterialTwoSided` (`VGMaterial.TwoSided`, `VirtualGeometryRenderer.twoSided`) draws both faces. A triangle faces the viewer iff `det(xyw of its clip positions) × _VGFrontSign < 0` (`VGClipBackFacing`), where `_VGFrontSign` is the sign of a front face's y-down pixel area under the GPU projection. A mirroring instance transform (negative determinant) reverses the winding.
  - The SW raster applies the rule to the exact integer pixel area: the front sign is flipped for a mirrored instance, and no area sign is rejected for a two-sided material.
  - The HW raster and the shadow caster keep hardware `Cull Back`. `VGFacingCorner` swaps corners 1 and 2 (reversing the winding) for every triangle of a mirrored one-sided instance, and for a back-facing triangle of a two-sided material. One-sided content pays one material fetch per vertex; only two-sided triangles pay for the three-vertex test. The three vertex invocations of a triangle evaluate the same expression, so they always agree.
  - The resolve turns a two-sided back face's normal toward the viewer.
  - Checked by `VGScaleValidation` ("facing"): one mesh with clusters on both paths, from the front and the back, one-sided, two-sided and mirrored, plus roof shadows.

### Resolve into URP

A full-screen raster pass writing `activeColorTexture` and `activeDepthTexture` (`SV_Depth`). Per pixel: load the vis sample and discard if not covered. Decode slot → `VGVisibleCluster` → instance + cluster → the 3 vertices. Transform them to clip space and compute **perspective-correct barycentrics and their screen-space derivatives** analytically from the triangle and the pixel position (the deferred-attribute-interpolation approach). Interpolate normal and UV, and sample the base map with explicit gradients. Build URP `InputData`/`SurfaceData` from `VGMaterial` and shade with `UniversalFragmentPBR` (main light + Forward+ additional lights, shadows from URP's shadow maps, ambient from SH). Write colour and depth. Debug views (`VGDebugView`): cluster colour, triangle colour, LOD level, SW/HW, depth.

### Materials

`VGMaterial` (80 B) mirrors the URP Lit inputs: base colour, metallic, smoothness, flags, UV0 tiling and offset (`_BaseMap_ST`), and slices into three `Texture2DArray`s set on `VGGpuRaster`: `BaseMaps` (sRGB albedo, alpha = coverage), `NormalMaps` (tangent space, Unity normal-map encoding, `UnpackNormalScale`) and `MaskMaps` (linear: R metallic, G occlusion, A smoothness, as URP Lit's metallic map with the occlusion map in G). `VGMaterial.FromUrpLit` converts a URP Lit material; an array that is not set reads a neutral stand-in.

- **Masked materials** (`VGMaterial.AlphaClip`, `VGMaterial.AlphaCutoff`, stored in flags bits 15:8 in 1/255ths, 0 = 0.5): URP Lit's rule `baseColor.a × baseMap.a < cutoff` is applied before the vis-buffer write in every rasteriser, with the material's UV tiling. It needs a base map (no base map = nothing clipped; `VGClusterAlphaClip`). The HW raster and the cluster shadow caster pass the map UV, slice and cutoff to the fragment stage and sample with hardware gradients. The SW raster reloads UV and 1/w for the corners of alpha-clipped triangles only and samples each covered pixel centre with perspective-correct UVs and analytic per-pixel gradients. The VSM cluster casters (`com.twest.ages.shadows`) apply the same test in their small-triangle and tile paths. The HZB is built from the vis buffer, so occlusion sees the holes. Alpha maps need coverage-preserving mips (`TextureImporter.mipMapsPreserveCoverage`, or `VGAlphaCoverage.PreserveCoverage` for textures made in code), or far foliage thins out. The cluster shadow caster now has a fragment stage with `discard`, which disables early depth for opaque clusters in the shadow map too (depth-only, cheap fragments).
- **Normal and mask maps** in the resolve: the tangent frame comes from the vertices (interpolated tangent, the bitangent sign of the first vertex, flipped for a mirrored instance as URP's odd-negative-scale sign), or, when a vertex has none, from the triangle's positions and UVs. The tangent is orthogonalised against the interpolated normal, the map is sampled with the analytic UV gradients, and a two-sided back face flips the final normal. The mask's occlusion goes to `SurfaceData.occlusion` (indirect light only, as in URP).
- Checked by `VGMaterialValidation` (masked foliage near and far against URP Lit with alpha clip, including shadows; a two-material trim-sheet pyramid at a coarse cut; a brick wall with normal and mask maps, stored and derived tangents) and by the native `Native~/run_tests.sh` (the builder's meshoptimizer calls).

### Main light shadows (`Runtime/Raster/VGShadowPass.cs`)

At `AfterRenderingShadows`, per cascade: cull with the same compute culler, against the light frustum (`VGFrameContext.CullPlanes`, no near plane, no occlusion) but with the **camera's** LOD cut, so the caster surface is the receiver surface. Then draw the clusters depth-only, all on the hardware path, into URP's main light shadow map, using URP's own cascade matrices and caster bias. URP only renders a shadow map when culling finds a caster, so the pass submits one degenerate shadow-only triangle whose bounds cover all instances. Casting shadows from a coarse proxy mesh instead leaves dark self-shadow specks wherever the proxy pokes through the detailed surface.

- **Shadow LOD floor** (`VGSettings.shadowLodTexels`, default 0.5). A cascade may use a cut whose error is up to that many of its own texels where this is coarser than the camera's cut (`VGFrameContext.LodFloorWS`, applied in the LOD rule as a minimum allowed world error). The caster then no longer matches the receiver exactly, so the cascade's caster depth bias grows by the same distance (pushed away from the light): URP's slope-scale mode biases light-facing casters by only 0.05 texel, which would show the difference as specks.
- **Shadow receiver culling** (`VGSettings.shadowReceiverCulling`, on). A cascade's light frustum holds far more than the camera sees: every caster around and behind the camera inside the cascade sphere. Each cascade gets the camera frustum, its far plane at the shadow distance and every plane widened by 8 of that cascade's texels (soft-shadow filter and normal bias), plus the direction shadows travel. An instance or cluster is culled when, for some plane, its bounds are wholly outside and the sweep direction does not point inwards: its shadow cannot reach anything the camera sees. The test is conservative per plane, so the image does not change (`VGPerfBenchmark` checks a subset of the clusters and an identical image).
- **Chunked shadow draws.** A hardware draw instance always runs `128 × 3` vertex invocations, and shadow clusters are mostly coarse and small, so most of those were degenerate. Shadow views (`VGFrameContext.HwChunkTriangles = 32`) append one hardware entry per 32 triangles of a cluster, with the chunk index in `instanceIndex` bits 30–31 (`VG_HW_CHUNK_SHIFT`), and the draw args hold 96 vertices. The camera's hardware path is unchanged.

## 3. Later

- **Shadows:** a compute (SW) rasteriser path for casters (32-bit atomic depth, copied into the atlas) to cut the hardware vertex cost; occlusion culling per cascade; additional (spot/point) light shadows; virtual shadow maps.
- **Streaming:** groups are already the unit (`groupIndex`). Pack groups into fixed-size pages, keep the coarse root pages resident, request pages for clusters that want finer LOD than is resident (GPU feedback buffer → CPU async loads), and treat non-resident children as "parent is the leaf" in the LOD rule.
- **Other:** quantised vertices, a per-mesh BVH, multiple materials with a material-classified resolve (tiles per material), Deferred rendering path (write GBuffer instead of shading), motion vectors and TAA, orthographic cameras, skinned or deforming meshes (out of scope).

## 4. Unity gaps and how we handle them

| Gap | Handling |
|---|---|
| No mesh/amplification shaders | Compute culling writes indirect args; HW path is `DrawProceduralIndirect` with `SV_VertexID`/`SV_InstanceID` fetching from structured buffers (vertex pulling). |
| 64-bit atomics | Writers use `#pragma require int64bufferatomics` + `#pragma use_dxc` and `InterlockedMax` on a `RWStructuredBuffer<uint64_t>` view of the raw vis buffer (SM 6.6). `RWByteAddressBuffer.InterlockedMax64` is **not** used: on Vulkan/RADV it compiled to a 32-bit atomic and dropped the depth word. **Open:** D3D12 is untested with a stride-8 structured view of the Raw stride-4 buffer; if it is rejected, allocate the vis buffer as `Raw | Structured`, stride 8. Unity has **no SystemInfo flag** for this, so `VGGpuRaster.IsSupported` = `ComputeShader.IsSupported(swKernel)`. If unsupported, the feature sets `VGScene.Enabled = false` and components show their `fallbackRenderer`. Readers (HZB, resolve) only use `Load2`, so no int64 needed. Targets: **Vulkan (Linux/Windows) and D3D12**; D3D11/GLES/WebGPU unsupported. Windows player is set to D3D12 first in ProjectSettings. A 32-bit two-pass fallback (depth pass, then ID-equals-depth pass) is a stretch goal. |
| Indirect args | `_VGArgs` is `IndirectArguments | Raw` so compute writes it as a `RWByteAddressBuffer`. Every dispatch whose size depends on scene content, direct or indirect, is 2D (`x ≤ 65535`; `linear = y*65535 + x`; `y` is clamped to 65535), through `VGDispatchArgs2D` / `VGDispatch.Groups2D`. A 1D dispatch of 64-thread groups stops at 4,194,240 items: Unity rejects a larger direct dispatch with "Thread group count is above the maximum allowed limit", and the instance cull then never ran. |
| URP integration | `ScriptableRendererFeature` + RenderGraph (`AddComputePass`, `AddRasterRenderPass`, `ImportBuffer`). Persistent per-camera buffers live in `VGViewResources` and are imported every frame. |
| Depth for URP lighting/effects | Resolve writes `SV_Depth` into URP's depth attachment before opaques, and the renderer uses Copy Depth "After Opaques", so SSAO, decals, soft particles and the opaque depth test all see VG. A depth *prepass* would miss VG: keep Depth Priming off. |
| Projection flip | VG buffers always use `GL.GetGPUProjectionMatrix(P, true)`. The resolve maps vis-buffer pixels to the camera target with the same y-convention; if the target is the back buffer (flipped), it flips y. We verify this in the compare toggle. |

## 5. Shared contracts (ours, change only via the ours)

| File | What |
|---|---|
| `Packages/com.twest.virtualgeometry/Runtime/Contracts/VGConstants.cs` | Limits, vis-ID bits, `_VGCounters`/`_VGArgs` word offsets, `VGPhase` |
| `.../Runtime/Contracts/VGLayout.cs` | `VGCluster` 96 B, `VGVertex` 32 B, `VGInstance` 144 B, `VGMaterial` 80 B, `VGVisibleCluster` 8 B, `VGMeshInfo` 16 B + **layout rule** + size check |
| `.../Runtime/ShaderLibrary/VGCommon.hlsl` | Byte-identical HLSL structs, constants, transforms, LOD rule, octahedral decode |
| `.../Runtime/ShaderLibrary/VGVisBuffer.hlsl` | Vis-buffer format, load/decode, `VGVisBufferWrite` (int64 `InterlockedMax` on `RWStructuredBuffer<uint64_t>`) |
| `.../Runtime/Contracts/VGShaderIds.cs` | All buffer/constant names and formats |
| `.../Runtime/Contracts/VGMath.cs` | `VGPacking`, `VGLodMath` (C# twin of the HLSL rule) |
| `.../Runtime/Contracts/VGMeshAsset.cs` | Asset layout + invariants (`Validate()`) |
| `.../Runtime/Contracts/VGScene.cs`, `VirtualGeometryRenderer.cs` | Instance registry, offset rebasing, scene GPU buffers |
| `.../Runtime/Contracts/VGViewResources.cs`, `VGFrameContext.cs`, `VGSettings.cs` | Per-camera buffers, RenderGraph handles, view constants, tunables |
| `.../Runtime/Contracts/VGBackends.cs` | `IVGCullingBackend` (B), `IVGRasterBackend` (C), discovery by type name, `VGNullRaster` |
| `.../Runtime/Contracts/VGStubCulling.cs` | CPU LOD-cut + frustum culler (stand-in for B) |
| `.../Runtime/Contracts/VGStubMeshFactory.cs` | Procedural multi-level DAG heightfield (stand-in for A) |

**Layout rule** (in `VGLayout.cs`): 4-byte scalars, float2/3/4 only; a float3 starts on 16 B and is followed by one scalar; float2 on 8 B; size a multiple of 16; no bool/half/matrix; same field order on both sides. This makes D3D structured-buffer layout equal to Vulkan std430. To add a field, replace a `reserved` one and bump `VGConstants.ContractVersion` / `VG_CONTRACT_VERSION`.

**Buffers** (all names in `VGShaderIds`): scene `_VGClusters _VGVertices _VGTriangles _VGInstances _VGMaterials` (structured, read-only after upload, absolute offsets); per view `_VGSwClusters _VGHwClusters` (structured `VGVisibleCluster`, capacity `maxVisibleClusters` each), `_VGCounters` (raw, 32 words), `_VGArgs` (indirect+raw, 32 words), `_VGVisBuffer` (raw, 8 B/pixel). Words 8..31 of counters and args are our private scratch.

**Culling → raster hand-off:** after `RecordCull(phase)`, the raster processes SW slots `[cnt[2], cnt[2]+cnt[3])` with `DispatchCompute(args, byteOffset 0)` (group → `cnt[2] + linearGroupId`; early-out past `cnt[3]`), and HW slots `cnt[4] + SV_InstanceID` with `DrawProceduralIndirect(args, byteOffset 16)`. HW and SW lists are separate, and the vis ID's bit 31 says which one a slot is in.

## 6. Risks

1. **64-bit atomics:** verified on Vulkan (AMD RADV) with `RWStructuredBuffer<uint64_t>` + `InterlockedMax`. `RWByteAddressBuffer.InterlockedMax64` silently acted as 32-bit there, so it is banned. **D3D12 is untested** (stride-8 structured view of a Raw stride-4 buffer may be rejected; fix = allocate `Raw | Structured`, stride 8).
2. RenderGraph raster pass with only a UAV and no real target: a dummy attachment may be needed. Pixel-shader UAV binding index rules differ per API.
3. Resolve calling URP Forward+ lighting from a full-screen pass relies on URP's light globals being bound at `BeforeRenderingOpaques`. If they aren't, move the resolve to `AfterRenderingOpaques` and write depth earlier.
5. meshoptimizer native plugin: the binary must be built per editor OS (Linux `.so` and Windows `.dll` committed; rebuild with `Native~/build_*`). Editor-only, so players are unaffected.
6. Flat per-instance cluster culling may exceed budget with very large meshes × many instances. The BVH is the planned fix.

## 7. Validation and measurements

The renderer runs with the real GPU culler (`VGGpuCulling`; `forceStubCulling` is off) and the test scene uses meshes built by the builder. All three validators pass on Vulkan (AMD Radeon 8060S, RADV), run one at a time in batch mode.

| Validator (`-executeMethod`) | Result |
|---|---|
| `VirtualGeometry.EditorTools.VGBuilderValidation.Run` | All pass. 1,009,200 triangles built in 1.3 s; 14,472 clusters / 7,894 leaves (1.83×); 1 root; cut area within 1% at 1.2–16 radii with 0 open edges; deterministic `.vgeo`. The whole run takes about 20 min because the crack check hashes every vertex of each cut. |
| `VirtualGeometry.Culling.VGCullingValidation.Run` | All pass. GPU and CPU visible sets are identical; the wall test rejects 100% of hidden clusters with 0 false rejections; culling + both HZB builds take 0.33–0.38 ms at 1920×1080 for 10k instances × 341 clusters. |
| `VirtualGeometry.Raster.VGRasterValidation.Run` (graphics, no `-quit`) | All pass. Depth integration with ordinary meshes and `_CameraDepthTexture` is exact; lit resolve matches URP Lit; SW/HW have identical coverage and depth within relative 1e-3; Alternate split has 0 holes; 300 Play-mode frames with the toggle off and on, 0 errors. |
| `VirtualGeometry.EditorTools.VGAutoRenderValidation.Run` (graphics, no `-quit`) | Automatic setup end to end: builds a two-material mesh and a nested prefab, converts them with the window's code, enters Play mode, and checks a captured frame: 3 instances registered, VG rasterises triangles, red top / blue bottom / green all show, and the frame matches the ordinary-mesh frame (mean difference 0.43 of 255). Captures: `docs/vg-auto/`. |

**Test scene** (`Assets/VGSamples/TestScene/VGTestScene.unity`): 1,024 instances of three builder-made rocks (1,047,552 / 262,144 / 147,456 triangles; built at Play by `VGMeshBuilder` through reflection, about 3 s), ordinary URP Lit primitives intersecting them, and a directional light with shadows. At 1920×1080, synchronized wall time per frame:

| Mode | Frame | CPU record | GPU wait | Rasterised |
|---|---|---|---|---|
| VG on | **3.1 ms** | 1.0 ms | 2.1 ms | ~52k clusters, ~6.1M triangles (99% SW) |
| VG off (ordinary `MeshRenderer`s, full meshes) | **52.3 ms** | 2.8 ms | 49.5 ms | ≈500M source triangles (estimate: 1,024 × ~486k average) |

Unity's own GPU timers (`Recorder`, `ProfilerRecorder`, `FrameTimingManager`, the editor GPU profiler with `profileGPU` forced on) all report 0 on Vulkan in batch mode, although they claim support. Per-pass times therefore come from Vulkan timestamps written by a diagnostics plugin (`Assets/VGSamples/GpuTiming/`, Linux editor; marks come from `VGPassMarks`): run `-executeMethod VirtualGeometry.Diagnostics.VGGpuTimingValidation.Run`. At 1920×1080, wide test view, with cluster shadows (ms): shadow cull 0.11, shadow raster 1.02, clear 0.04, cull main 0.30, SW raster 0.50, HW raster 0.04, HZB ×2 0.24, post cull and raster 0.02, resolve 0.13, rest of URP 0.13; **2.5 ms GPU total** (46.7 ms with VG off). Splitting raster from resolve did not change this (2.56 ms on the next run). The table above predates VG shadow maps.

**Integration notes:** `VGMeshAsset.bounds` now encloses every cluster AABB at every LOD (builder and stub fixed; `Validate()` checks it). The raster validator forces the stub culler only for its SW/HW split test. `VGMaterial.ShaderColor` converts inspector colours the way URP does in either colour space (the project is Linear; URP Lit and the resolve match exactly). The vis-buffer clear is the first pass each frame, before any cull, raster or HZB pass (all passes disable culling and RenderGraph keeps record order).

**Known issues and untested items:**
- **Shadow speckles: fixed.** VG instances now cast shadows from their own clusters (section 2). `VirtualGeometry.Raster.VGShadowValidation.Run` compares a near view against full ordinary meshes: clearly darker pixels fell from 6,552 (proxy shadows) to 2,988, the rest being single pixels along silhouettes; four cascades match too (2,888). Cost at 1920×1080: about +1.1–1.4 ms per frame, for ~37k shadow clusters. Captures: `shadow_before`, `shadow_after`, `shadow_reference`. Only the main directional light casts VG shadows. Each cascade holds its own cluster lists (about 24 MB per cascade per camera at the default capacity).
- Shadow casting still goes into URP's own cascade map; a replacement shadow system that ignores that map should turn the feature's Cast Shadows off. **D3D12 untested,** including the open stride question (section 4). The Windows plugin DLL (`Editor/Plugins/Windows/x86_64/vgmeshopt.dll`, MinGW cross-build, imports only KERNEL32 and msvcrt) **has not been loaded on Windows**. **The on-screen UI** (toggle button, C key, readout) is exercised by the validator but not checked by eye.
- The VG-off comparison renders the full 1M-triangle source per instance, so the 17× gap measures what VG avoids rather than a tuned LOD baseline.

**Open the test scene:** open the repository root as a Unity project with Unity 6000.7.0f1 (Vulkan on Linux), open `Assets/VGSamples/TestScene/VGTestScene.unity`, and press Play. The rocks build in a few seconds. Press **C** or the on-screen button to switch VG on or off; the top-left box shows CPU/GPU ms, instances and VG cluster/triangle counts. Debug views are under the renderer feature on `Assets/Settings/VG_URP_Renderer.asset` → VirtualGeometry → Settings → Debug View. Captures are in `Assets/VGSamples/TestScene/Captures/` (`test_vg`, `test_ordinary`, `test_clusters`, `test_rasterpath`, `test_lodlevel`, plus `stub_*` from the stub checks).
