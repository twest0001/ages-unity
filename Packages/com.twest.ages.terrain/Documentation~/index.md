# AGES Terrain

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Heightfield terrain with continuous level of detail, painted layers, holes, collision and runtime editing. URP only.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). Known gaps: `docs/STATUS.md`.

## Create a terrain
- **GameObject > AGES > Terrain > Terrain** makes a flat terrain asset in `Assets/` and an object with `AgesTerrainComponent` and `AgesTerrainCollider`, centred on the world origin (or on its parent).
- **Tools > AGES > Terrain > Create Sample Scene** (import the **Terrain sample** from the Hub first) builds a small hilly terrain with grass, rock and dirt layers, a camera and a sun.
- **Tools > AGES > Terrain > Import Unity Terrain**, with a Unity terrain selected, resamples its heights, holes and layer weights into a new asset.

The component needs the `AgesTerrain` shader. Layers are `AgesTerrainLayer` assets (**Create > AGES > Terrain > Terrain Layer**) listed on the terrain asset: albedo, normal, mask (height in blue), tint, tiling in metres, blend type and physics material.

## Brush
With a terrain selected, pick **AGES Terrain Brush** in the Scene view tools. It raises, smooths, flattens, adds noise, paints layers and cuts holes (Shift inverts), and stores each finished stroke in the terrain asset. Ctrl+Z undoes a whole stroke.

## Grass
Add `AgesTerrainGrass` next to the terrain and list varieties: a mesh, a material with GPU instancing, the painted layer that sets the density, density per 100 square metres, cull distance and scale range. Cells stream around `Camera.main` in Play mode and the Scene view camera otherwise.

## Foliage
Add `AgesTerrainFoliage` and list plant types (mesh, instanced material, painted layer or -1, seed density, radius, scale range). The plants are simulated over the whole terrain when it is created; use **Regenerate** in the component menu after editing.

## Layout
A terrain is `componentsX × componentsY` components. Each has 1 or 2 subsections per side with `subsectionVerts` samples (a power of two). `spacing` is metres between samples, `heightStep` metres per 16-bit step; the middle value, 32768, is height 0. Terrains are not rotated or scaled.

## From scripts
`AgesTerrainComponent` offers `TrySample`, `Raycast`, `Apply` (brush edits), `ReadRegion`, `WriteRegion` and `Revert`. `Edited` reports the changed region.

## Check
Run `Ages.Terrain.Tests.Validate.Run` in batch mode .

## Not built
Debugger window, foliage painting and per-instance culling, grass exclusion volumes.
