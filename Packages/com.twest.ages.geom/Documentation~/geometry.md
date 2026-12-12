# AGES Geometry

Library `ages_geom`, system name `geom`, namespace `Ages.Geometry`.

## Editor

### Geometry Tools

`Window/AGES/Geometry Processing/Geometry Tools` works on the selected object or mesh asset.

1. Pick an operation on the left; its settings are in the middle.
2. **Run**. Large meshes run as a job with a progress bar and **Cancel**; the target is not changed yet.
3. Look at the result in the preview (wireframe, UV checker, UV layout, before/after) or in the Scene view.
4. **Keep** to continue with another operation, or **Discard**.
5. **Apply** puts the result back with Undo. **Save as** writes a new mesh asset. **Bake recipe** saves the steps you ran.

Meshes that belong to an imported model cannot be overwritten: save them as new assets.

### Mesh Report

Open edges (red) and sliver triangles (yellow) are drawn in the Scene view. The issue list offers fixes
(fill holes, weld, flip an inside-out mesh, self union).

### LOD Generator

Select objects with a MeshFilter, set the levels and press **Generate LODs**. Each level is simplified
from the original, saved in `Assets/AgesGeometry/LODs` and added to an LODGroup.

### Recipes and import rules

A **Geometry Recipe** is an ordered list of operations. **Geometry Import Rules** apply a recipe and LOD
levels to models by folder or asset label; keep the asset at `Assets/Settings/GeometryImportRules.asset`.
Skinned and blend-shape meshes are skipped, and a mesh whose operations fail is left as imported.
After changing which models a rule matches, press **Reimport matching models** on the rules asset.

## Scripting

An `AgesMesh` is a mesh in the library. Operations are requests: `Execute()` runs now, `Run()` schedules a
job. Either way you get a `GeometryReport`; a failed operation leaves its meshes as they were.

```csharp
using var a = new AgesMesh();
using var b = new AgesMesh();
a.SetMesh(wall).ThrowIfFailed();
b.SetPrimitive(PrimitiveKind.BoxSphere, new Vector3(0.5f, 0, 0), new Vector3Int(16, 16, 16));

using var subtract = AgesGeometry.Boolean(a, b, a, GeometryDefaults.Boolean(BooleanKind.Difference),
                                          null, Matrix4x4.Translate(hit.point - transform.position));
subtract.Execute().ThrowIfFailed();
meshFilter.sharedMesh = a.ToMesh();
```

For runtime use keep the request and run it as a job:

```csharp
GeometryOp op = subtract.Run();
op.Completed += done => { if (done.Report.Succeeded) meshFilter.sharedMesh = a.ToMesh(); };
```

| Group | `AgesGeometry` |
|---|---|
| Solid | `Boolean`, `SelfUnion`, `PlaneCut`, `FillHoles`, `Weld`, `Orient`, `Components`, `Extract`, `ConvexHull` |
| Surface | `Simplify`, `Remesh`, `Normals`, `Tangents`, `Unwrap`, `PackUvs` |
| Voxel | `MarchingCubes`, `Solidify`, `Offset`, `DistanceField` |

Options come from `GeometryDefaults`; change fields on the returned struct.

### Queries

```csharp
using var spatial = new AgesSpatial(mesh, winding: true);
spatial.Build();
spatial.Raycast(rays, hits);                  // or ScheduleRaycasts from a job chain
spatial.ClosestPoints(points, closest);
spatial.Winding(positions, inside);           // about 1 inside, 0 outside
```

After the mesh changes, `Build()` again. Queries do not allocate managed memory.

### Components

- **Mesh Source** keeps an editable mesh for a MeshFilter; `Apply()` shows it and updates the collider.
  The source asset is never changed.
- **Slicer**: `Slice(worldPlane)` cuts the object in two capped halves with convex colliders.
- **Boolean Brush**: `Apply()` subtracts, adds or intersects a sphere or box as a job.

## Rules worth knowing

- Import welds identical positions, so UV and normal seams do not open the solid. Export splits them again.
- Booleans, volumes and voxel tools expect closed meshes; the Mesh Report shows open edges.
- Material slots are Unity submeshes (at most 64).
- Meshes that are not Read/Write enabled can be edited in the editor but not in a player build.
- Results are the same bits whether an operation runs on one thread or many.
