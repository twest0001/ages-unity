# AGES Physics

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

A second physics world that runs beside Unity's PhysX, with its own components.
Nothing in it collides with PhysX objects unless an AGES Physics Mirror copies
them in. Amber banners, amber gizmos and the "AGES" tag in the Hierarchy mark
what belongs to this world.

## Getting started

1. `GameObject > AGES > Physics > Static Floor`, then `Box Body` a few times.
2. Press Play. A world object appears if the scene has none; add one yourself
   (`Physics World`) to set substeps, iterations and gravity.

## Components

| Component | What it does |
|---|---|
| AGES Physics World | Steps the simulation after `FixedUpdate`. |
| AGES Body | Static, kinematic or dynamic body, with a Rigidbody-like API. |
| AGES Box / Sphere / Capsule / Convex / Mesh / Terrain Collider | Shapes. Colliders on children join the body above them. |
| AGES Surface | Walkable slope and step rules for character queries. |
| AGES Joint | Fixed, hinge, ball, slider, cone-twist or custom constraint with limits, drives and breaking. |
| AGES Physics Mirror | One-way copy of PhysX level geometry and kinematic bodies. |

## Assets

- **Physics Material** — friction, restitution, density, surface type.
- **Collision Settings** — channel names and presets; set the project's one in
  `Project Settings > AGES > Physics`.
- **Geometry** — cooked convex hulls, triangle meshes and height fields.
  Re-cooked when the source asset is re-imported.

## Tools

- `Window > AGES > Physics > Physics Debugger` — stats, bodies, contacts,
  joints, events, pause and step.
- Scene view overlay "AGES Physics" — draw all shapes, contacts, islands.
- `Tools > AGES > Physics > Convert Selection from PhysX`, `Cook All`,
  `Validate All`.

## Code

```csharp
body.AddForce(Vector3.up * 5, ForceMode.Impulse);
if (AgesPhysics.Raycast(origin, direction, out var hit, 100f)) Debug.Log(hit.distance);
```

`AgesPhysics.RaycastBatch` runs many queries in a Burst job and returns its
`JobHandle`. `AgesPhysicsWorld.GetCharacterQueryProvider` gives the AGES
character mover a query function it can call from its own jobs.

## Limits

- Only integration, narrowphase and the group solve run in parallel, through the
  host's job-backed `parallel_for`. In the editor this gives no speed-up yet:
  1,000 bodies take about 12.7 ms per step.
- Terrain colliders ignore the transform's rotation and scale.
