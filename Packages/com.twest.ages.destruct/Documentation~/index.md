# AGES Destruction

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Nothing here has been run yet; this describes what the code is written to do.

## Make a collection

1. **Create > AGES > Destruction > Collection**.
2. Assign a **closed, convex** source mesh and a material that uses the `AGES/Destruction/Lit` shader (URP).
3. Edit the recipe. Steps run in order:
   - **Fracture**: Voronoi, Clustered, Radial, Brick, Planes or Slices. Empty targets means every leaf.
   - **Cluster**: groups the children of a node, so it breaks into groups first.
   - **Delete**, **Anchor**: edit nodes by index.
4. Press **Fracture** in the inspector.

Submesh 1 of the built mesh is the cut faces; give it its own **Interior Material** if you like.

## Use it

Add **GameObject > AGES > Destruction > Destructible** with the collection selected. The scene gets a destruction
world and an AGES Physics world by itself. Object scale is ignored: bake size into the source mesh.

| Setting | Effect |
|---|---|
| Anchored | Stands still until broken. |
| Ignore Impacts | Only strain and fields break it. |
| Damage Scale | Multiplies the break thresholds. |
| Keep Debris | Pieces are never removed. |

**Thresholds** are impulses in N·s. The defaults match UE 5.9 and suit heavy impacts; lower them in the
collection's settings if nothing breaks.

## Break it from code

- `AgesDestructionWorld.ApplyStrain(position, radius, strain)`.
- **AgesDestructionField**: a radial blast.
- `onEvent` on the world or the destructible reports breaks and removals.

## Debug

Select a destructible in Play mode with Gizmos on: lines join the pieces that still hold each other, from green to
red as strain builds.

## Try it

**Tools > AGES > Destruction > Create Demo Scene**, then press Play: a ball drops on a brick wall.
**Tools > AGES > Destruction > Run Validation** checks the library and bindings without physics.
