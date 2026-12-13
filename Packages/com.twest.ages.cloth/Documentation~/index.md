# AGES Cloth

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Cloth for skinned meshes. One `AgesCloth` component simulates one mesh; its bones keep animating and the cloth
follows them as far as the painted max distance allows.

## Quick start

1. Select a `SkinnedMeshRenderer` and open **Window > AGES > Cloth > Create Cloth Asset**.
2. Pick how vertices are pinned (top band, vertex colour, uniform or none) and a settings preset, then **Create and cook**.
   The component is added to the renderer.
3. Add collision: right-click the body's `SkinnedMeshRenderer` > **AGES > Fit Cloth Capsule Shapes To Bones**, or right-click a
   transform > **AGES > Cloth Shapes From PhysX Colliders**.
4. Press Play, or try it without play mode with **Window > AGES > Cloth > Preview**.

## One click: make cloth from ordinary meshes

Curtains, banners and flags that are plain `MeshFilter` + `MeshRenderer` objects need no skeleton and no asset window.

1. Select the objects in the Hierarchy (as many as you like). In **Window > AGES > Cloth > Create Cloth Asset** the button
   **Select fabrics** selects every mesh in the open scenes whose name or material says curtain, fabric, cloth, banner, flag, drape and so on.
2. **GameObject > AGES > Cloth > Make Selected Into Cloth**, or right-click a Mesh Renderer > **AGES > Make Cloth**, or the button
   **Make selected into cloth** in the cloth window. One progress bar, one Undo step.
3. Press Play. The cloth hangs from its pinned vertices and moves in the scene's **Cloth Wind**.

What it does for each object: the original renderer is switched off and a child object `<name> Cloth` takes over with the same mesh and
materials (so prefab instances and the original stay intact). Split vertices (hard edges, UV seams) are welded for the simulation only; the render
mesh keeps its seams. With several submeshes, the ones whose material says fabric are cloth, otherwise all.

Pins (max distance 0): the vertices of the top band (**Pin height band**, a fraction of the object's height; at least one row), and with
**Pin where it touches geometry** the vertices within **Touch distance** of other meshes in the scene (poles, arches, rails), in the upper
60% of the object. Upward-facing surfaces (floors) never pin. If touching would freeze more than 40% of the vertices (cloth lying on a wall),
only the top third keeps its touch pins. Free vertices may move further the further they are from a pin.

On wide, shallow pieces (height under 0.8 times the width: swags, round fabrics) a contact line with at least 4% of the vertices that spans most of the width counts as the attachment itself: then only that line is pinned
and not the top band, so the rest can sway. Tall hanging pieces such as curtains always keep their full top edge.

**Add colliders from nearby geometry** (on by default, **Collider margin** 0.3 m) fits collision shapes to the meshes around each cloth, so wind cannot push it
through columns, walls, arches or balcony rails. Round vertical pieces become capsules; every other surface is cut into pieces about 0.4 m across and each piece
gets a thin box lying on it (oriented along the surface, so an arch or a slanted wall is followed instead of filled by one big block). A box reaches 0.35 m into the solid
behind the surface, so a fast gust cannot tunnel through, and only boxes some vertex can reach are kept: the area searched is the cloth's bounds plus the farthest it can move
from its rest shape (its largest max distance) plus the margin. Which side the cloth is on is read from the vertices hanging right over the piece.
They sit under one `Cloth Colliders` object, are shared by the cloths of one run, are listed in each `AgesCloth.shapes`, and are removed again by Revert when no cloth uses them.
A column the rest pose already touches is left out, and a box that would stand on vertices lying far behind its surface stops short of them.
The collision thickness is set from how far the drawn mesh sits from the (much coarser) simulation mesh, so the drawn vertices, not just the simulation ones, stay out of colliders.
(The SDF package is not used for this yet.) Made cloth also steps in slices of at most 1/60 s whatever the editor frame rate, with a bending floor so hems and thin trim strips stay straight in gusts.

Defaults follow the size: tall and narrow (height at least 2.5x the width) is a **Banner**, at least 1.2 m tall a **Curtain**, smaller a **Flag**.
Untick *Pick settings by size* to choose a preset yourself. Assets go to `Assets/AGES/Cloth/` (or next to the scene, per the AGES path settings).
If the scene has no `AgesClothWind`, one is added; with the wind package installed it takes its direction and speed from the first wind source.

**Revert to static mesh** (window button, GameObject menu, or the button on the cloth object's Made Cloth component) switches the original back on and
removes the cloth object. The generated assets stay; delete them if you do not need them.

## Components

| Component | What it does |
|---|---|
| `AgesCloth` | The instance. Asset, optional settings and overrides, shapes, LOD, velocity scale, teleport thresholds, world-collision layers. `Reset()` and `Teleport(reset)` act on the next step. |
| `AgesClothShape` | Sphere, capsule, tapered capsule, box or convex mesh on a bone. With `autoShapes` a cloth uses every shape under its skeleton root. |
| `AgesClothWind` | Wind along the object's forward axis, everywhere or in a box, with gusts. Several add up. |
| `AgesClothAnchor` | Holds the cloth particle nearest to its object (a stake, a hand, a hook) while enabled, with a strength, a free radius and a break force. With a Rigidbody on the object, the cloth pulls back on it. |
| `AgesClothWorld` | Runs the frame. Created automatically. |
| `AgesMadeCloth` | Marks a cloth object made by Make Cloth and remembers the original renderer for Revert. |

Sizes are in the units of the object they are on; a scaled bone scales its shapes.

## Schedules

`AgesClothWorld.schedule` picks how a frame is stepped. Both give bit-identical results.

- **Jobs** (default): one Burst job per cloth, then one deform job per cloth. The main thread is free until rendering.
- **Step**: the library's own step on the main thread, which spreads the work over the host's job system.

Work starts in `LateUpdate`, after animation, and is finished just before rendering.

## Assets and settings

`AgesClothAsset` holds the simulation meshes, painted maps, bones and the cooked native data. It does not recook on
its own: the inspector shows **Stale** when its inputs changed. `AgesClothSettings` holds every solver setting; the
presets are Cape, Skirt, Flag, Curtain, Heavy Leather and Silk. A component's own settings replace the asset's default.

## Painting

**Window > AGES > Cloth > Weight Painter** shows the simulation mesh at the selected cloth. Left drag paints the value,
Shift drag smooths. Max distance, backstop distance and backstop radius are in metres; the other maps are 0 to 1.
A max distance under 1 mm keeps the particle on the skeleton (drawn white). **Cook** after painting.

## Collision with the world

Set `worldCollision` on a cloth to collide with PhysX sphere, capsule, box and convex mesh colliders near it
(at most 256, nearest first). Colliders under the cloth's own skeleton root are ignored: use shapes for those.
A convex mesh collider needs a readable mesh.

## Coming from Unity Cloth

Right-click the `Cloth` component > **AGES > Convert To AGES Cloth**. Max distance, collision-sphere distance, colliders,
stretching and bending stiffness, damping, friction, gravity and self-collision are carried over. The two solvers differ,
so treat stiffness values as a starting point. The Unity component is disabled, not removed.

## Debugging

**Window > AGES > Cloth > Debugger** draws the sim mesh, normals, max distance, backstops, tethers, colliders, contacts,
anim drive, self-collision and reference space, and shows instance, particle and memory counts.
**Tools > AGES > Cloth > Validate All Cloth Assets** checks every asset and preset and logs `AGES-PASS` or `AGES-FAIL`.

## Runtime pins, tearing and particles (tarps)

A cloth can be held, torn and read at runtime, for tarps, sails, banners and nets that players grab, tie down and rip.

**Cook it free.** Runtime pins act only on particles the asset leaves free. A cloth that is pinned only at runtime
needs no painted pins and a large max distance everywhere (paint max distance high, or in Make Cloth turn off
*Pin top* and *Pin near geometry*, then raise the max distance map). Long-range tethers come from painted pins, so a
cloth held only by runtime pins stretches more: give it more iterations or stiffer edges.

```csharp
var cloth = tarp.GetComponent<AgesCloth>();
// Grab the corner nearest the stake; let go above 400 N.
int pin = cloth.AddPinNearest(stake.position, searchRadius: 0.3f, strength: 1, maxDistance: 0, breakForce: 400);
cloth.AttachPin(pin, stakeBody, Vector3.zero, pullBody: true); // follows the body; the cloth pulls on it
cloth.PinBroke += (c, e) => Debug.Log($"pin {e.pin} let go at {e.force.magnitude:0} N");

cloth.tearStretch = 2.2f;                 // edges tear past 2.2x their rest length
cloth.Torn += (c, t) => Debug.Log($"rip at {t.position}");

if (cloth.TryGetPin(pin, out var s)) Debug.Log($"{s.status}: {s.force.magnitude:0} N on the stake");
```

| Call | What it does |
|---|---|
| `AddPin(particle, target, strength, maxDistance, breakForce)` / `AddPinNearest(point, …)` | Pins a simulation particle (active LOD) at a world point; returns the pin id. Strength 0 to 1 (1 = rigid); the particle is free within `maxDistance` m; the pin lets go above `breakForce` N (0 = never). |
| `SetPinTarget`, `AttachPin(pin, Transform)`, `AttachPin(pin, Rigidbody, offset, pullBody)` | Moves the pin, or makes it follow a transform or a rigidbody every frame. `pullBody` applies the pin's force back on the body in `FixedUpdate` (two-way coupling through pins; contact between cloth and bodies stays one-way). |
| `SetPinLimits`, `RearmPin`, `RemovePin`, `ClearPins` | Change how a pin holds; hold again after a break; let go. |
| `TryGetPin(pin, out ClothPinState)` | Force on the cloth (N, world; the holder feels the opposite), the step's peak force, the particle's position and the status (Holding, Broke, Released, Kinematic). |
| `PinBroke` event | Raised on the main thread after the frame's step, once per break. |
| `tearStretch`, `maxTearsPerFrame`, `hideTornTriangles` | Edges stretched past `tearStretch` times their rest length tear (0 = off), at most `maxTearsPerFrame` per frame. Edges at a holding pin never tear: the pin's break force decides there. Torn triangles stop catching wind and stop being drawn. |
| `Torn` event, `Tears`, `TearEdges(pairs)`, `RepairTears()` | New tears, every tear so far (particle pairs, oldest first; send them to other machines and replay them with `TearEdges`), and mending. Tears belong to a LOD: a LOD change mends them. |
| `ReadParticles(NativeArray<Vector3>, Space)`, `GetParticlePosition`, `FindNearestParticle` | Particle positions after the last step, without allocating. |
| `WriteParticles(positions, velocities, Space)` | Overwrites positions (and velocities, m/s) for network correction; fixed particles are skipped. |

Pins and tears are saved with the cloth's state, so they survive a hot swap of the native library.

Cost: a 32x32 tarp in a gusting storm steps in about 0.27 ms with four pins and tearing, about 0.26 ms without.

## Sample

Import **Cloth sample** from the Package Manager (or press **Samples** in the AGES Hub), run **Tools > AGES > Cloth > Create Sample Scene**
once Unity has compiled it, and press Play. By hand: add `ClothSampleScene` to an empty object in a scene with a camera and a light. Six scenes: cape run, skirt, flag in wind, curtain with falling bodies, a crowd of 32 capes and
a hot swap. All content is generated by code.

## Limits of 1.0

- The cloth is drawn by a copy of the mesh: blend shapes on cloth submeshes are lost.
- A shape added on a transform that was not a bone or shape before restarts that cloth.
- Cloth simulation is on the CPU, and so is the vertex write-back.

## Component scale and presets

- A uniformly scaled component simulates correctly: settings that are distances stay in component lengths and scale
  with it, and gravity and wind stay world values. Air drag, lift and pressure act the same
  at any scale. Non-uniform scale is not supported (the largest axis is used).
- The `UE 5.9 Skeletal Mesh` settings preset is the 5.9 defaults plus the legacy backstop (5.9 turns it on for assets
  migrated from older versions; new ones have it off). 5.9's skeletal mesh component also teleports at 3 m and resets
  after a teleport; the **UE 5.9 Teleport Defaults** button on the `AgesCloth` inspector writes those. 5.9's skeletal
  meshes also default to the older solver, which no setting can select here.
