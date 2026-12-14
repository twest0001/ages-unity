# Virtual Geometry (`com.twest.virtualgeometry`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Clustered level of detail for URP: an editor builder cuts meshes into clusters with a LOD hierarchy, the GPU culls them (frustum and two-pass HZB occlusion), and a software and hardware rasteriser writes a visibility buffer that is resolved to URP Lit. VG instances cast shadows from their own clusters into URP's main-light cascades.

This is AGES's own code under the MIT licence (`LICENSE.md`). It contains no Unreal Engine code. The editor builder uses meshoptimizer 1.3 (MIT), vendored in `Native~/meshoptimizer/` and shipped as an editor-only plugin.

## Use

1. Open **Window > AGES > Virtual Geometry** and click **Use VG for this scene** (or **Use VG for the whole project**).
2. Press play. Press **C** to switch VG on and off.

That is all: the window builds virtual geometry data for every static mesh above the triangle threshold, adds a **Virtual Geometry Renderer** to each object that uses it (one Undo step for a scene), and adds the **VirtualGeometry** renderer feature to the active URP renderer. If the feature is missing, the window shows a **Fix** button. Meshes with several materials work (one material per submesh). Skinned, tiny and alpha-tested meshes are left as ordinary meshes; the window lists each skipped object with the reason, and a click selects it.

- **Generated data** goes to `Assets/AGES/VirtualGeometry/` (the AGES root from Project Settings > AGES), never the Assets root.
- **Per model:** tick **Enable Virtual Geometry** at the top of a model's importer inspector. Its data is then rebuilt every time the model is reimported. **Enable on new model imports** in the window makes that the default for new models.
- **Stale data** (the model changed since the data was built) is rebuilt automatically when the model is reimported or a scene opens; the window also lists it with a **Rebuild** button. Switch this off with **Rebuild stale data automatically**.
- **Remove:** **Remove VG from this scene** takes the renderers away again (Undo works); **Remove VG from the whole project** also removes the renderers from prefab assets, deletes the generated data and clears the import checkboxes.
- **Settings** (minimum triangles, static objects only) are saved in `ProjectSettings/VirtualGeometry.asset`.
- By hand: **Assets > AGES > Virtual Geometry > Build From Selected Mesh** builds data for a mesh, and you can add a Virtual Geometry Renderer yourself. Renderers you set up by hand are never changed by the automatic setup.
- **LOD groups:** only an object's first LOD level is converted; its virtual geometry replaces every level and the group's culling distance, so the object draws at any distance with cluster LOD. While VG draws it, the group is held at its first level (lower levels never show, small first-level parts that were not converted keep drawing); when VG is off (the **C** toggle, or a GPU without 64-bit atomics) the group switches and culls its levels as before. Data converted by 0.1.0 for lower levels is removed by the next conversion.
- **Near fallback:** set **Near Fallback Distance** on a renderer to draw its ordinary mesh (own materials, shadows and LOD group) closer than that to the main camera (or `VirtualGeometryRenderer.nearViewer`), and virtual geometry farther away. Use it for objects whose look virtual geometry cannot match, such as custom or weathering shaders. A 10% band keeps objects at the edge from switching every frame.
- **Showing and hiding from game code:** switch the ordinary renderer's `enabled` off and on as usual; the virtual geometry follows it. (The component hides the ordinary mesh with `forceRenderingOff`, which is not saved.) To show an effect that only the ordinary material has (a highlight through a property block), switch the Virtual Geometry Renderer off for that time.
- **Deferred renderers:** VG surfaces are written into the GBuffer before deferred lighting, so point, spot and area lights and their shadows reach them as they reach other opaques (VG surfaces are on the Default rendering layer; decals are not applied to them). Forward and Forward+ renderers shade them in the resolve as before.
- Test scene: `Assets/VGSamples/TestScene/VGTestScene.unity`.

Design, validators and measured frame times: `docs/DESIGN.md` §9.

## Limits

- **Prefabs:** **Use VG for the whole project** (or **Use VG for prefab assets**) edits the prefab assets themselves. Nested prefabs and variants are handled, because each prefab gets renderers on its own objects and the others inherit them. Prefab assets have no Undo; Remove undoes it. A scene conversion leaves objects that belong to prefab instances alone, unless **Add overrides to prefab instances in scenes** is ticked, in which case it adds the renderers as prefab overrides.
- D3D12 is untested; the Windows plugin has not been loaded on Windows.
- Only the main directional light casts VG shadows. VG surfaces do not receive AGES virtual shadow map shadows yet.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
