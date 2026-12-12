# World streaming: editor tools

## Workflow

1. Create **Streaming Settings** (`Assets > Create > AGES > World Streaming > Streaming Settings`): grids, proxy layers,
   output folder. Create **Stream Layers** for content that gameplay switches.
2. Mark content where the defaults are not enough. Without markers every root object is one streaming unit.
   - `Stream Unit`: this subtree streams on its own.
   - `Stream Always Loaded`: never streamed out (managers, sky, things scripts look up).
   - `Stream Layer Member`: layers; drop a Stream Layer on objects in the Hierarchy or Scene view.
   - `Stream Grid Override`: another grid or proxy layer.
3. `Window > AGES > World Streaming > Scene Splitter`: **Preview** shows the cells without writing files;
   **Split** writes the cell scenes, the layout and a persistent `<name>_Streaming` scene.
4. **Proxies** tab (or `Tools > AGES > World Streaming > Build Proxies`): merged stand-ins for distant cells.
5. Open the `_Streaming` scene, put a **Streaming Source** on the camera or player, press Play.
6. `Window > AGES > World Streaming > Streaming Debugger` shows the cells, sources, layers and timings. The
   **Streaming Cells** overlay draws the cells in the Scene view and opens picked cells for editing.

## Rules the splitter follows

- The source scene is never changed. Splitting the same input again changes no file.
- Objects that reference each other go to the same cell, because Unity keeps no references across scenes.
- Lookups at runtime (`GameObject.Find`, singletons) are not seen; the report lists scripts that make them.
- Cameras, streaming sources, streaming worlds and objects without renderers, colliders or terrain are always loaded.

## Not covered yet

- Lightmaps, occlusion culling, NavMesh and reflection probes need baking with the cell scenes open.
- Proxies are merged meshes only (no simplification).

## Batch use

`SceneSplitter.Split(sceneAsset, settings, options)` and `ProxyBaker.Build(layout)` run the same code without UI.

## Shortcuts

`AGES/World Streaming/Scene Splitter` and `AGES/World Streaming/Streaming Debugger` can be bound in
`Edit > Shortcuts`. In the windows: F1 docs, F5 refresh; in the debugger Space pauses and `.` steps.
