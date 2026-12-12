# Terrain: editor tools

Follows `docs/EDITOR-UX.md`: every window derives from `AgesWindow`, every inspector from `AgesInspector`, menus under `Window/AGES/Terrain/`, `Tools/AGES/Terrain/`, `Assets/Create/AGES/Terrain/`, `GameObject/AGES/Terrain/`; no modal dialogs.

## 1. Workflow

1. `GameObject > AGES > Terrain > Terrain` creates an asset and object (or `Import Unity Terrain…` converts a `TerrainData`).
2. Sculpt and paint with the **terrain brush tool** in the Scene view.
3. Add layers, assign a grass type to a layer, add a foliage volume.
4. Play: debug LOD, cells and timings. Ship.

## 2. Inspectors

| Type | Sections |
|---|---|
| `AgesTerrainComponent` | Asset; Layers (reorderable, drag textures to add); Level of detail (LOD0 screen size, distributions, blend range, forced LOD); Collision (LOD, physics layer); Grass |
| `AgesTerrainAsset` | Layout (read-only after creation, with sizes in m and MiB); Height scale; Import/export raw 16-bit heightmap |
| `AgesTerrainLayer` | Textures; tiling; blend type; physics material; grass type |
| `AgesGrassType` | variety list with density, cull distances, scale, jitter, alignment |
| `AgesFoliageType` | Placement; Simulation; Rendering |
| `AgesFoliageSpawner` | types, tile size, unique tiles, steps, seed |
| `AgesFoliageVolume` | bounds handle; Generate / Clear (background `Progress` task) |

## 3. Scene view

- **Brush tool** (`EditorTool`) with an `Overlay`: mode, radius, strength, falloff, target layer. Shortcuts `AGES/Terrain/{Raise,Smooth,Paint,Hole}`, `[` and `]` for radius. One Undo step per stroke, storing the touched rectangles from `region_read`.
- **Paint foliage** mode in the same tool (add and erase instances of the selected types).
- Gizmos: component borders, per-component LOD colour, grass cells, foliage volume.

## 4. Windows

`Window/AGES/Terrain/Terrain Debugger` (`[AgesTool]`):

```
┌ Terrain Debugger            [● terrain gen 1]                [?] [⋮] ┐
│ Target ▾            │ Components (LOD heat map, click to ping)        │
│ Visible comps   64  │ ┌─────────────────────────────┐                │
│ Draw instances 256  │ │ 0 0 1 2                     │                │
│ Grass cells   40/60 │ │ 0 1 1 2                     │                │
│ LOD ms / grass ms   │ └─────────────────────────────┘                │
│ [Stats] [Grass] [Log]                                                 │
└───────────────────────────────────────────────────────────────────────┘
```

`Window/AGES/Terrain/Foliage Preview`: runs `foliage_simulate` for a spawner and draws one tile from above, by type and age, with a step slider.

## 5. Validation (with fix buttons)

- Layer missing textures → "Use default textures".
- Grass type on a layer that is not in the terrain → "Add layer".
- Layout above the atlas limit → "Reduce components".
- Height range clipping on import → "Double height step".
- Foliage radius of zero → "Set 1 m".
- Shader or URP pipeline missing → "Open graphics settings".
