# AGES Texture Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Use

1. `Window/AGES/Texture Graph/Create Sample Graph`, or `Assets/Create/AGES/Texture Graph` for an empty one.
2. A graph is a list of nodes (op name and pin settings), parameters and named outputs; edit it in the Inspector.
3. `Window/AGES/Texture Graph/Preview` shows the outputs. **Bake outputs to PNG** on the asset writes them next to it.
4. At run time add **AGES/Texture Graph** to a GameObject, pick the graph and a renderer, and map outputs to material
   properties. Override parameters with the controls on the component or with `AgesTextureGraph.SetParameter`.

## Tools

| Tool | What it does |
|---|---|
| Asset inspector | Reports what the library rejects in the graph; bakes its outputs |
| `Window/AGES/Texture Graph/Export` | Bakes every selected graph |
| `Window/AGES/Texture Graph/Evaluation Debugger` | Passes, cached nodes and pool memory of the last plan; clears the pool |
| `Tools/AGES/Texture Graph/Validate All` | Checks every graph asset and logs the problems |

Kernel definitions: `kernels.md`.

## Limits

- No node-and-wire editor yet.
- Needs compute shaders and a built `ages_texgraph` library.
- One plan runs at a time in the whole process.
- Player builds carry the kernels the editor stores on each graph asset; the list is refreshed before every build.
