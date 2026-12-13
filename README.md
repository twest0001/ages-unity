# AGES: Awesome Game Engine Systems

> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**
> Epic Games does not make, support or endorse AGES. Unreal and Unreal Engine are trademarks of Epic Games, Inc.

> ## EXPERIMENTAL: 0.1.0-experimental
> This is an early public release. APIs, asset formats and native ABIs can change without notice. Almost all testing is on **Linux**. Most systems have also been tested on Windows 11 (Direct3D 12) ([`docs/STATUS.md`](docs/STATUS.md)). Do not ship a product on it without your own testing. Read the [licence section](#licence) before you build anything with it.

AGES takes large engine systems that Unity does not have (virtual geometry, a second physics world, sky and atmosphere, animation retargeting and motion matching, ability and movement prediction, procedural generation and more) and ships them as **hot-swappable native libraries behind a plain C ABI**, with Unity (URP) packages on top. The same libraries are meant to be bound to other engines later. Systems derived from Unreal Engine source are licensed under the Unreal Engine EULA; AGES's own code is MIT.

## Install

Install the two core packages, then add every other system from inside Unity.

**1. Add the two core packages** (**Window > Package Manager > + > Install package from git URL**, one URL at a time):

```
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.editor
```

**2. Open Window > AGES > Hub** and use **Available systems**. Search or filter by category (Physics, Rendering, Animation, Audio, Gameplay, World, Netcode, Tools), then press **Install**. The Hub adds the system's AGES dependencies first, in order, from the same source as the core packages: if you added core from a tag or commit (`...com.twest.ages#v0.1.0`), every system uses that same `#v0.1.0`, so versions match. A system shows **Installed**, **Not installed** or **Update** (when the catalog has a newer version), and **Install all** adds a whole category. **Remove** warns when other installed systems need that one and offers to remove them too. Unity needs Git installed for git URLs; the Hub says so if it is missing or the network fails.

**Manual alternative.** Unity does not resolve git dependencies between these packages for you, so you can also add **each package you need and the AGES packages it depends on** by URL, one per package, in the same dialog or in `Packages/manifest.json`:

```
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.hsm
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.sky
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.physics
https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.virtualgeometry
```

For example `"com.twest.ages.sky": "https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.sky"` in the manifest.

Dependencies between AGES packages are listed in each `package.json`. The ones to remember: nearly every system needs `com.twest.ages` and `com.twest.ages.editor`; `physanim` needs `physics` and `anim`; `destruct` needs `physics`; `retarget`, `motion`, `rigvm` and `animgraph` need `anim`; `ability.netcode` needs `ability` and `netcode`; `move.netcode` needs `move` and `netcode`. The prebuilt native libraries ship inside the packages (`Plugins/<OS>/x86_64/`).

To work on the repository itself, clone it and open the root as a Unity 6000.7.0f1 project (the first import is slow). Contributor notes are in [`docs/dev/README.md`](docs/dev/README.md).

## Systems

Every system is its own Unity package (`com.twest.ages.<name>` unless noted) with a README. Most also have a manual in the package's `Documentation~/` folder and a design document under `docs/systems/`. Measured numbers and gaps per system are in [`docs/STATUS.md`](docs/STATUS.md).

**Foundation**

| System | Package | What it does |
|---|---|---|
| Core and loader | `com.twest.ages` | C ABI, handles, hot-swap loader, binding generator, licence gate. |
| Netcode base | `com.twest.ages.netcode` | Link abstraction, tick clock and rollback history shared by predicted systems (needs Netcode for GameObjects). |
| Editor kit | `com.twest.ages.editor` | The AGES hub, house style and shared editor controls. |

**Rendering**

| System | Package | What it does |
|---|---|---|
| Virtual geometry | `com.twest.virtualgeometry` | Clustered LOD meshes, GPU culling, software and hardware raster, cluster shadows. AGES's own code (MIT). |
| Virtual shadow maps | `com.twest.ages.shadows` | Paged shadow maps for URP: directional clipmaps, spot and point lights, caching. |
| Dynamic global illumination | `com.twest.ages.gi` | Real-time bounce and emissive light for URP. |
| Many lights | `com.twest.ages.manylight` | Hundreds of shadowed local lights by stochastic sampling. |
| Screen-space lighting | `com.twest.ages.sslight` | Ambient occlusion, contact shadows, reflections and subsurface scattering. |
| Distance fields | `com.twest.ages.sdf` | Mesh and global signed distance fields with a baker and debugger. |
| Virtual texturing | `com.twest.ages.vt` | Runtime virtual texture pages with a page table and feedback. |
| Sky | `com.twest.ages.sky` | Physically based sky, atmosphere, height and volumetric fog, volumetric clouds. |
| Volumetrics | `com.twest.ages.volume` | Sparse volume textures and ray-marched volumes (smoke, fire, clouds as objects). |
| Post-processing extras | `com.twest.ages.post` | Histogram auto exposure, local exposure and lens flares (depth of field and convolution bloom are not ported yet). |
| Layered materials | `com.twest.ages.materials` | Layered materials, layer blends and material instances. |
| Terrain | `com.twest.ages.terrain` | Heightfield terrain with continuous LOD, painted layers, grass and foliage. |
| Water | `com.twest.ages.water` | Oceans, lakes and rivers with Gerstner waves, water queries and buoyancy. |
| Wind and vegetation | `com.twest.ages.wind` | Wind sources, bone wind for instanced foliage, a foliage ecosystem. |
| Storm director | `com.twest.ages.storm` | A timeline of weather phases (calm, build-up, peak, eye, back wall, aftermath) driving sky, clouds, wind, rain, lightning and flood water, with seeded gusts, countdown events, storm presets and editor preview. |
| Storm looks | `com.twest.ages.looks` | Lighting, sky, fog and post looks per storm phase blended by the director, and a lights-come-back-on wave for house lights. |
| Strand hair | `com.twest.ages.hair` | Groom cooking, guide simulation and strand rendering. |
| Particle effects | `com.twest.ages.vfx` | CPU and GPU particle simulation with sprite and mesh rendering. |
| Deformers | `com.twest.ages.deform` | Mesh deformer graphs compiled to GPU kernels. |
| Texture graph | `com.twest.ages.texgraph` | Procedural textures from node graphs, compiled to compute kernels. |

**Physics and animation**

| System | Package | What it does |
|---|---|---|
| Physics | `com.twest.ages.physics` | A second rigid-body world beside Unity's: solver, joints, queries, CCD. |
| Physics animation | `com.twest.ages.physanim` | Ragdolls and physics-driven animation on the AGES physics world. |
| Destruction | `com.twest.ages.destruct` | Fracture, strain-based breaking, anchoring and debris on AGES physics bodies. |
| Cloth | `com.twest.ages.cloth` | Skinned-mesh cloth simulation with collision. |
| Soft-body flesh | `com.twest.ages.flesh` | Tetrahedral soft-body flesh and muscle for characters. |
| Vehicles | `com.twest.ages.vehicles` | Wheeled vehicles: tyres, suspension, drivetrain, aerodynamics. |
| Animation | `com.twest.ages.anim`, `.retarget`, `.motion` | Batch playback, any-skeleton retargeting, full-body IK, motion matching, inertialization, motion warping. |
| Animation graph | `com.twest.ages.animgraph` | Animation graphs with state machines, blend spaces, montages and sync groups. |
| Rig graph | `com.twest.ages.rigvm` | A graph virtual machine for procedural rigs. |
| Face rig | `com.twest.ages.facerig` | Face rig evaluation to joints, blend shapes and material maps. |
| Customizable characters (experimental) | `com.twest.ages.custom` | Runtime that builds character meshes and textures from a compiled model. |
| Geometry processing | `com.twest.ages.geom` | Booleans, cuts, hulls, simplification, remeshing, UV unwrap, voxel tools. |

**Gameplay and world**

| System | Package | What it does |
|---|---|---|
| Smart objects | `com.twest.ages.smartobjects` | Slots, claims and batched queries for world objects that agents use. |
| State machines | `com.twest.ages.hsm` | Hierarchical state machines ticked in Burst jobs, with a debugger. |
| Abilities | `com.twest.ages.ability`, `.ability.netcode` | Attributes, effects, tags, abilities and cues, with client prediction. |
| Movement | `com.twest.ages.move`, `.move.netcode` | Character movement with rollback and client prediction. |
| Environment queries | `com.twest.ages.envq` | Spatial queries for AI (generate, test, score points) and perception. |
| Navigation | `com.twest.ages.nav` | Tiled navigation meshes, path, point and ray queries, off-mesh links, agents with local avoidance. |
| Crowds | `com.twest.ages.crowd` | Lane-graph crowds with avoidance, gates and presenters. |
| Dialogue | `com.twest.ages.dialog` | Branching dialogue graphs and runtime with a debugger. |
| Gameplay extras | `com.twest.ages.gplay` | World conditions, targeting, smart object interactions, property binding batches. |
| Input mapping | `com.twest.ages.input` | Actions, mapping contexts, modifiers, triggers, chords and remapping over the Input System. |
| UI flow | `com.twest.ages.uiflow` | Screen stacks and queues, input routing, hold actions and button prompts on UI Toolkit. |
| Gameplay cameras | `com.twest.ages.camera` | A camera stack with blends, collision, framing and shakes. |
| Cinematics | `com.twest.ages.cine` | Sequences of tracks and sections with blending, events and camera cuts. |
| Character IK | `com.twest.ages.ik` | Two-bone limbs, hands gripping moving handles with curled fingers, foot placement, full-body reach, look-at. |
| World streaming | `com.twest.ages.stream` | Automatic grid cells, streaming sources, layer sets, proxies. |
| Replay | `com.twest.ages.replay` | Record a networked match, play it back, scrub, kill cams. |
| Procedural generation | `com.twest.ages.pcg` | A node graph that samples terrain, splines and volumes and spawns instances. |
| Celestial ephemeris | `com.twest.ages.ephem` | Sun, moon and planet positions and a day cycle. |

**Audio**

| System | Package | What it does |
|---|---|---|
| Audio graph | `com.twest.ages.audiograph` | Sample-accurate procedural audio graph with click-free hot swap. |
| Audio modulation | `com.twest.ages.audiomod` | Modulation buses, audio zones, layered ambience, motor sounds, analysis. |
| Music | `com.twest.ages.music` | MIDI songs, a music clock, beat-synced commands, step sequencer patterns. |

Not built: an ML deformer. Out of scope: anything Unity already covers well (upscaling, ECS, replication).

## Requirements

- **Unity 6000.7.0f1** with **URP 17.7**.
- **Windows x64** or **Linux x64**. There is no macOS build. Linux (Vulkan) is the main tested platform; Windows status is in [`docs/STATUS.md`](docs/STATUS.md).
- Netcode for GameObjects 3.x for the netcode packages, the Input System package for input mapping and UI flow.

## Quick start

1. Install the two core packages, then one system from **Window > AGES > Hub > Available systems**, for example State Machines (`com.twest.ages.hsm`).
2. Open **Window > AGES > About**, read the disclosure and the Unreal Engine EULA, and record acceptance. Player builds are refused until you accept (switchable there).
3. Open **Window > AGES > Hub**: it lists every installed system with its native library status and links to its windows.
4. Try the system. For state machines: **Assets > Create > AGES > State Machines > State Machine**, then **GameObject > AGES > State Machines > State Machine Host**, and open **Window > AGES > State Machines > State Machine Debugger** in Play mode. Most package READMEs have their own quick start; where a package has a `Documentation~/` folder, the manual is there.

## Hot swap

Each system is a separate native library with one exported entry point. Unity only ever binds a tiny, stable loader (`ages_loader`); the loader opens each system library from a uniquely named copy, so it can be replaced while the editor runs. In the editor:

1. Rebuild a library (see [`docs/dev/README.md`](docs/dev/README.md)). The editor notices the new file in `native/out/<preset>/`, or you run **Tools > AGES > Swap Now**.
2. At a frame boundary the loader saves the old library's state, loads the new library, re-registers host-owned assets and restores the state.
3. If any step fails, the old library keeps running and the console says why. **Window > AGES > Core > Swap History** lists swaps and can revert one.

Hot swap is editor only: players load the libraries once. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) has the full sequence and the C ABI rules.

## Licence

- **Our own code is MIT** (`LICENSE`): ABI headers, loader, core, CLI host, scripts, docs, virtual geometry and the C# bindings outside `EpicDerived/` folders.
- **Code derived from Unreal Engine source** lives only in `native/epic/`, `native/systems/*/epic/` and `Packages/*/**/EpicDerived/`. It is licensed under the **Unreal Engine EULA only** ([`LICENSE-UnrealEngine-EULA.md`](LICENSE-UnrealEngine-EULA.md)); it is never MIT. Every package that contains or links such code carries a copy of the EULA. The native libraries that link it are covered by the EULA as a whole.
- **If you ship a product that includes the derived parts**, you accept the EULA, and Epic's royalty terms apply to your product: currently 5% of that product's gross revenue after its first $1,000,000 lifetime gross, with the thresholds and exceptions in EULA sections 21 and 22. Read the EULA text; it is the authority, not this summary. Credits text is required where your product has credits (EULA section 9(a)).
- **No representations or warranties** are made about the Unreal Engine technology in AGES. It is provided "as is"; any end user licence for a product that embeds it must disclaim the same.
- Third-party code keeps its own licence: see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) and [`NOTICE.md`](NOTICE.md).

## Status and known issues

AGES is experimental: expect breaking changes and rough edges. Almost all testing is on Linux (Vulkan). Most systems have also been tested on Windows 11 (Direct3D 12). Hot swap works in the editor only, and AGES targets URP only. Known issues and the measured numbers are in [`docs/STATUS.md`](docs/STATUS.md).

## Reporting problems

Open an issue on this repository's GitHub issue tracker. Please include: Unity version, OS and GPU, the packages and versions installed, the console log, the **Window > AGES > About** text, and steps to reproduce. For a crash, say which AGES library was loaded (**Window > AGES > Hub** shows the native library status). Pull requests are welcome for code under our own licence; changes to EULA-licensed code fall under the EULA's Modified Code terms (you grant Epic rights in what you publish), so please read them and open an issue first.

## More documentation

[`docs/STATUS.md`](docs/STATUS.md) (status, measurements, known issues), [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) (C ABI, hot swap, threading), [`docs/EDITOR-UX.md`](docs/EDITOR-UX.md) (editor house style), [`docs/DESIGN.md`](docs/DESIGN.md) (virtual geometry design), `docs/systems/<name>/DESIGN.md` (per-system designs), [`docs/SOURCES.md`](docs/SOURCES.md) (provenance of ported and vendored code), [`docs/dev/README.md`](docs/dev/README.md) (building and contributing), [`RELEASE-NOTES.md`](RELEASE-NOTES.md).
