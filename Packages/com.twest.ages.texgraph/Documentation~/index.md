# AGES Texture Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Use

1. `Assets/Create/AGES/Texture Graph/Texture Graph (node editor)` makes an empty node graph (`.agtg`); double-click it to
   open the graph editor. `Tools/AGES/Texture Graph/Create Sample Node Graph` makes a finished example (bricks, noise,
   a color ramp and a normal map).
2. Add nodes from the Add menu (one per node type of the library), wire image ports together, and finish each texture
   with a **Texture Output** node. Blackboard **Input** variables become graph parameters. An optional **Graph Settings**
   node sets the default size and pixel format.
3. The importer turns the `.agtg` file into a texture graph asset (the main object); its Inspector lists problems with a
   fix button and has **Bake outputs**, which keeps each output as a texture inside the file.
   The older list-based asset (`Assets/Create/AGES/Texture Graph/Texture Graph`) still works and is edited in the Inspector.
4. `Window/AGES/Texture Graph/Preview` shows the outputs. **Bake outputs to PNG** on the asset writes them next to it.
5. At run time add **AGES/Texture Graph** to a GameObject, pick the graph and a renderer, and map outputs to material
   properties. Override parameters with the controls on the component or with `AgesTextureGraph.SetParameter`.

## Tools

| Tool | What it does |
|---|---|
| Node graph editor (`.agtg`) | Graph Toolkit editor with one node per library node type, typed ports, problems marked on nodes |
| Importer inspector | Bake setting, outputs, problems, **Fix: regenerate node classes** when the library changed |
| `Tools/AGES/Texture Graph/Regenerate Node Classes` | Rewrites the generated node classes from the library's catalog |
| Asset inspector | Reports what the library rejects in the graph; bakes its outputs |
| `Window/AGES/Texture Graph/Export` | Bakes every selected graph |
| `Window/AGES/Texture Graph/Evaluation Debugger` | Passes, cached nodes and pool memory of the last plan; clears the pool |
| `Tools/AGES/Texture Graph/Validate All` | Checks every graph asset and logs the problems |

Kernel definitions: `kernels.md`.

## Limits

- Gradient and curve inputs are text on the node (`0:#000000 1:#FFFFFF`, `0,0 1,1`): Graph Toolkit ports cannot hold them.
- Nodes show no thumbnails yet; use the Preview window.
- Graph Toolkit graphs have no subgraphs here yet.
- Needs compute shaders and a built `ages_texgraph` library.
- One plan runs at a time in the whole process.
- Player builds carry the kernels the editor stores on each graph asset; the list is refreshed before every build.
