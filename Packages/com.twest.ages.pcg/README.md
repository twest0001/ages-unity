# AGES Procedural Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Graph-driven procedural generation: points are sampled from terrain, splines and volumes, filtered, and spawned as GPU
instances or pooled prefabs. Generation runs on the Unity job system, can be split into world-anchored cells, and can follow
the camera at run time.

## Licence

| What | Licence |
|---|---|
| C# in this package outside any `EpicDerived/` folder | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| C# in `EpicDerived/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |
| Native library `ages_pcg`, which contains code from `epic/` folders | Unreal Engine EULA only |

**Royalties** (EULA sections 21 and 22): a product built with this package is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project.

## Use

1. Add a `Procedural Generator` component (`Component/AGES/Procedural`), give it a graph asset and a box size.
2. Add sources that the graph reads by tag: `Terrain Source`, `Spline Source` (needs `com.unity.splines`), `Volume Source`,
   `Point Set Source`, `Mesh Source`, `Parameter Set Source`.
3. For large areas turn on **Partitioned**; for generation around the camera also turn on **Runtime Generation** and put a
   `Generation Source` on the camera.

A scene gets a `Procedural World` on demand (not saved). Add your own to change the frame budget, worker limit, floating
origin or cache size. `ProceduralWorld.GenerateNow` generates synchronously.

Distances are metres, Y is up. The sample in `Samples~/ProceduralForest` builds its graph from code; run
`Tools/AGES/Procedural Graph/Set Up Forest Sample` after importing it.

## The editor

- **Graph:** `Assets > Create > AGES > Procedural Graph > Procedural Graph`, or **New Graph** on a generator. The toolbar cooks the
  graph, regenerates, picks which generator's numbers the nodes show, and opens the tools below. Drop meshes or prefabs onto a
  spawner node to add entries. Blackboard variables are the graph's parameters; turn on **Override pins** on a node to drive a
  setting from one.
- **Data Inspector** and **Profiler** (`Window > AGES > Procedural Graph`): the points and attributes a node produced, and the time
  each node takes.
- **Scene view:** the `AGES Procedural` overlay draws debug boxes (nodes with **Debug draw**), one node's points and the
  generated cells.
- Drag a graph from the Project window into the Scene to get a generator.

`scripts/gen_pcg_nodes.py` writes the node classes from the settings header; `--check` fails when they are stale.
`Tools > AGES > Procedural Graph > Build Forest Graph` writes the sample's graph as an editable asset.

## Graphs from code

```csharp
var b = new GraphBlobBuilder("Rocks");
// AddNode / Connect / AddMeshSpawner ... (see Samples~/ProceduralForest/ForestGraph.cs)
var asset = ProceduralGraphAsset.Create("Rocks", b.Build(), meshes, prefabs, assetId);
```

## What it uses

- `BatchRendererGroup` for instances (`Graphics.RenderMeshInstanced` where BRG is unavailable, or with
  `forceInstancedFallback`). Per-instance floats reach materials whose shaders declare `_AgesCustomN` as DOTS-instanced
  properties.
- `RaycastCommand` for the world raycasts a graph asks for, in the scene's physics scene.
- `TerrainCallbacks`, so an edited terrain regenerates only the cells over the edit.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Procedural Graph**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub and the generator's inspector. Generated assets go to the AGES generated-files folder (`Procedural/Presets`, see Project Settings > AGES).

| Preset | What it adds |
|---|---|
| Forest Scatter | Rolling terrain, a soft-edged area that thins the trees towards its edge, noise clumps, pines and oaks, and a few boulders. The `Density` graph parameter changes the tree count. |
| Rocks Along a Spline | A spline with boulders and pebbles scattered along it and dropped onto the ground. Move the knots and the rocks follow. |
| Fenced Path | A spline with stepping stones down the middle and a two-rail fence 1.6 m either side. |
| Village | A grid of small houses with ragged edges (noise and a soft area) and oak trees around it. |

Each preset creates a terrain, the source objects (tagged spline or area), a generator and a `.procgraph` asset, and generates at once. The meshes and materials are made from primitives (`Procedural/Presets`), so a preset works in an empty URP scene. Applying a preset again reuses the existing graph asset, so your graph edits stay.


## Tests

```
Unity -batchmode -projectPath . -executeMethod Ages.Pcg.Tests.Validators.RunAllRuntime -quit
Unity -batchmode -projectPath . -executeMethod Ages.Pcg.Tests.Validators.DomainReload      # no -quit
Unity -batchmode -force-vulkan -projectPath . -executeMethod Ages.Pcg.Tests.Validators.RunEditorAll # editor checks, reload, screenshots; no -quit
```

Each check logs one `AGES-PASS` / `AGES-FAIL` line. The checks live in one assembly, `Tests/Editor/`
(`Ages.Pcg.Editor.Tests`), as `public static partial class Validators`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
