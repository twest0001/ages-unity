# Deform: editor design

Sections follow `docs/EDITOR-UX.md` §14. **Built** = code exists; **planned** = not built. The editor windows are planned; none is built.

## 1. Workflow

1. Create: *Assets > Create > AGES > Deform > Graph* (built). Templates: *Linear Blend Skinning Graph* (built); others planned.
2. Author: nodes, pins and links in the Inspector's list view (built, plain fields); Graph Toolkit editor (planned).
3. Cook: *Assets > AGES > Deform > Cook Graph* (built); cook on save through an importer (planned).
4. Test: add *AGES/Mesh Deformer* to a skinned or static mesh, assign the program, press Play (built).
5. Debug: Console diagnostics name the node (built); debugger window (planned).
6. Ship: the program asset and its compute shaders are normal assets; the native library ships in the package.

## 2. Assets and components

| Item | Inspector |
|---|---|
| `DeformGraphAsset` (built) | `graphs` (name, type, nodes, links), `resources`, `variables` |
| `DeformerProgramAsset` (built) | read only: id, kernels. Planned: buffer and binding summary |
| `MeshDeformer` (built) | Program, Bounds padding. Planned: bones, typed variable fields, morph sliders, output mode, issue list with fixes |

## 3. Windows (planned)

*Window > AGES > Mesh Deformer > Debugger*

```
+ Instances ---------+ Dispatches (last frame) ----------------+
| > Hero (skin)      | kernel  groups  constants  bindings     |
|   Flag (jiggle)    | k0      128     256 B      7            |
|                    +-----------------------------------------+
|                    | Buffers: name, count, bytes, flags      |
+--------------------+ [Show HLSL] [Log] [Swap status]         +
```

Data: `stats_get`, `instance_get_buffers`, `program_get_info`, `program_get_kernel`, `program_get_bindings`, and the last plan kept by `DeformerSystem`.

## 4. Scene overlays (planned)

Bounds of each deformed mesh; a heat view of one vertex mask (data from `instance_get_buffer_data`).

## 5. Graph editor (planned)

`.deformgraph` in Graph Toolkit: kernel, data interface, constant, variable, resource and loop nodes; typed ports with their domain; Setup, Update and Trigger graphs; diagnostics on nodes by `node_id`. It writes the same model as `DeformGraphAsset`, so the cooker does not change.

## 6. Validation rules

| Rule | Fix |
|---|---|
| The program reads bones or masks and the mesh has no bone weights | Use a skinned mesh, or remove the Skin and Mask nodes |
| The program reads morphs and the mesh has no blend shapes | Add blend shapes or remove the Morph node |
| Linked pins differ in type or domain | Make both pins match (the diagnostic names the node) |
| A cycle outside a loop | Route it through loop entry and return nodes |
| Nothing is written | Link into an Output node or a persistent resource |

## 7. Build order from here

1. Make the package compile; run the validator.
2. A sample graph and scene (skin + tangents), with the GPU readback test in play mode.
3. `MeshDeformer` inspector with the issue list.
4. Debugger window.
5. Graph Toolkit editor and importer.
