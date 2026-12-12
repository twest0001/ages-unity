# Dynamic global illumination: design (ages_gi)

Awesome Game Engine Systems (AGES), system **gi**. Dynamic diffuse GI and reflections in the style of UE 5.9: a **surface cache** (mesh cards captured into an atlas and lit there), a world-space **radiance cache** (probe clipmaps), screen-space probe gathering and reflections, all tracing distance fields in software. Our name is **Ages GI**.

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing. This design was first written before the UE 5.9 GI source had been read; names in the port map (§3) marked "read" were checked against it later.

## 1. How to read UE paths here

Our files never spell Epic's name for this system. In this document and the tracks:
- `<R>` = the first folder in the "UE 5.9 runtime source" column of `docs/dev/SCOPE-ALL.md` row 29, and `<S>` = the second (its shader folder);
- `<P>` = the file name prefix those folders use (the same word as the folder's last component).

When a derived file is added, its `Original:` line gives the path with these same placeholders and cites this section.

## 2. Scope and milestones

| M | Content |
|---|---|
| M1 | CPU core: card generation from meshes, surface-cache atlas allocation, resolution and capture scheduling, radiance-cache clipmaps and probe update scheduling, plugin, state |
| M2 | Unity: card bake asset, card capture into the atlas, direct lighting of the cache (shadows through the `sdf` global field), sky as the miss radiance, debug views |
| M3 | Probe tracing, multi-bounce on the cache, screen probe gather, composite as indirect diffuse |
| M4 | Reflections (traced and cache-lit, with roughness fallback to probes) |
| M5 | Translucency volume, two-sided foliage, quality presets, performance |

**Left out, and why**

| Left out | Why |
|---|---|
| Hardware ray tracing paths, and the path-traced reference folder | URP has no ray-tracing pipeline we can target |
| Heightfield and landscape cards, water, hair | need terrain (row 19), water (20), hair (18) |
| Coupling to our virtual geometry for capture | Unity draws the capture meshes; later, optional |
| UE material graph integration, layered materials | Unity materials render their own capture pass |
| Editor UI, console variables, UObject and render-thread glue | replaced by our ABI, settings struct and Unity tools |

**Legal:** surface-cache GI is on the freedom-to-operate list (SCOPE-ALL §2.1, §7.3). The EULA gives no express patent licence.

## 3. Port map (UE 5.9 → AGES)

**PORT** = into `native/systems/gi/epic/` or `Shaders/EpicDerived/`. **OWN** = our code. Names marked "read" were checked against the full 5.9.0 source.

| UE 5.9 source | Name | Decision |
|---|---|---|
| `Developer/MeshUtilities/Private/MeshCardRepresentationUtilities.cpp` (+ `MeshRepresentationCommon.cpp`) | read, **ported** | surfel voxelisation and cluster fitting in `epic/src/gi_card_gen.cpp`; our BVH replaces Embree |
| `<R>/<P>SceneData.h`, `<P>Scene.cpp`, `<P>SceneRendering.cpp`, `<P>MeshCards.cpp` | read, **partly ported** | page bins, card resolution and capture refresh in `epic/src/gi_surface_cache.cpp`; virtual page table, feedback, mip levels and card eviction (`<P>SceneRendering.cpp` requests) still to do |
| `<R>/<P>SurfaceCache*.cpp`, `<P>SceneCardCapture.{h,cpp}` | read names, not ported | PORT capture priority and budgets |
| `<R>/<P>RadianceCache.{h,cpp}` | read names, not ported | PORT clipmap, probe allocation and update rules |
| `<R>/<P>SceneDirectLighting*.cpp`, `<P>Radiosity.cpp` | read names, not ported | PORT tile selection and update budgets |
| `<R>/<P>ScreenProbeGather*.{h,cpp}`, `<P>Reflection*.cpp` | seen / unverified | pass structure only (Unity feature) |
| `<S>/<P>CardCommon.ush`, `<P>CardCapture`/base-pass shaders | unverified | PORT card sampling; capture shader is OWN (URP) |
| `<S>/<P>SceneDirectLighting*.usf`, `<P>Radiosity*.usf` | unverified | PORT |
| `<S>/<P>RadianceCache*.usf/.ush`, `<P>RadianceCacheCommon.ush` | seen | PORT |
| `<S>/<P>ScreenProbe*.usf/.ush`, `<P>ScreenTracing.ush`, `<P>TracingCommon.ush`, `<P>Position.ush`, `<P>Material.ush` | seen / unverified | PORT |
| `<S>/<P>Reflection*.usf`, `<P>TranslucencyVolume*` | unverified / seen | PORT (M4, M5) |
| `Random.ush`, `FastMath.ush`, `ColorMap.ush`, debug text shaders | — | never ported (third-party or debug) |

Third party: none expected; We list every `.tps` under the ported folders in `docs/SOURCES.md`.

## 4. Library and C ABI

One library `ages_gi` (system `gi`), contract `native/systems/gi/include/ages/ages_gi.h`. It does the CPU decisions; the host owns every GPU resource. It never links `ages_sdf` (ARCHITECTURE §1): the two meet in the host's shaders.

| Group | Functions | Class |
|---|---|---|
| Defaults | `default_settings` | ANY |
| Cards | `cards_build` (mesh triangles → card records) | ANY (pure; call from a job in the editor) |
| Scene | `scene_create/destroy`, `mesh_register/release`, `instances_create/destroy/update` | MAIN |
| View | `view_create/destroy`, `view_set_settings`, `view_get_settings` (clamped; size textures from it), `view_update` (one frame: returns counts), `view_write` (fill host arrays), `view_stats` | MAIN |

Frame: `view_update(camera, settings)` picks card resolutions, allocates atlas rectangles, chooses captures, lighting updates and probe traces within budgets; `view_write` copies those lists and the card and probe tables to host buffers. The host then captures, lights, traces and gathers on the GPU.

- No `up` direction is needed on the CPU: cards are in mesh space, clipmaps are cubes. Distances are host units; defaults are converted with `ages_space.meters_per_unit`.
- Deterministic: same calls, same output; ties break by id.
- **State:** meshes (card records), instances, view settings, frame counters. Atlas and probes are rebuilt after a swap (all captures dirty).

## 5. Unity binding (`com.twest.ages.gi`)

- **Components:** `AgesGIWorld` (owns the scene, settings), `AgesGIObject` (a mesh renderer taking part, optional emissive boost), `AgesGICameraSettings`.
- **Assets:** `AgesGICardSet` (cards cooked per mesh), `AgesGIQuality` (settings presets: Performance, Balanced, High).
- **`AgesGIRendererFeature`** (URP 17 RenderGraph): capture pass (each requested card rect drawn orthographically into albedo, normal, emissive, depth atlases) → direct light of cache → multi-bounce → probe trace → screen probe gather → temporal filter → composite; reflections after.
- **Editor tools** (`docs/EDITOR-UX.md`, UI Toolkit, `AgesWindow`/`AgesInspector`): `Window/AGES/Dynamic Global Illumination/Debugger` (atlas viewer, probe and card counts, budgets, timings), `.../Card Baker` (bake many meshes with progress and cancel); card-set inspector with 3D card preview and stale warning with a Rebake fix; Scene overlay (cards, surface cache, radiance probes, indirect only); gizmos; `GameObject/AGES/Dynamic Global Illumination/World`; `Tools/AGES/Dynamic Global Illumination/Add Selection`; icons for each type.

## 6. Dependencies

| Needs | On `main`? | For |
|---|---|---|
| `ages_core`, loader, ABI, `com.twest.ages(.editor)` | yes | everything |
| URP 17 | yes | renderer feature |
| `sdf` (row 22) | **no** | M2+ tracing: global distance field and mesh SDF sampling. M1 does not need it |
| `sky` | yes | miss radiance (host passes the sky cubemap) |
| `vsm`, `vg`, `sslight` | optional / in progress | sharper cache shadows, screen traces |

## 7. Tests and validator

Native ctests `ages_gi_*`: `cards_box` (a box gives 6 cards, full coverage), `cards_degenerate`, `atlas` (no overlap, free and reuse), `schedule` (budgets respected, oldest first), `radiance_clipmap` (scrolling keeps probes that stay in range), `state_roundtrip`, `fuzz_state`, `validation`, `space_invariance`. CLI: `ages_host_cli swaptest gi v1 v1`.

Unity validator `Ages.Gi.Tests.Validate.Run` (`AGES-PASS`/`AGES-FAIL`): `gi.layout`, `gi.cards`, `gi.capture`, `gi.cornell` (colour bleed in a closed box), `gi.dynamic` (moving a light updates within N frames), `gi.swap`, `editor.audit`, `editor.windows`, `editor.undo`.

## 8. Licence

Derived code only in `native/systems/gi/epic/` and `Packages/com.twest.ages.gi/Shaders/EpicDerived/`, with the AGES derived-file header and Epic's notices verbatim. Our code is MIT. No Epic trademarks in any name. The package ships the EULA, notice and fork statement (ARCHITECTURE §1a).
