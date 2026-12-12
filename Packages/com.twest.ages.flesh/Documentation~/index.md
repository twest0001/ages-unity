# AGES Flesh

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Soft bodies on skinned characters.

1. `Tools > AGES > Flesh > Create Sample Scene` makes a two-bone tube with flesh on it.
2. For your own character, open `Window > AGES > Flesh > Flesh Builder`, pick a closed skinned mesh and create the asset.
3. A `Flesh Body` component simulates it in Play mode. Add `Flesh Collider` components and list them on the body.
4. `Tools > AGES > Flesh > Validate` cooks and steps the sample and logs `AGES-PASS` / `AGES-FAIL`.

Add a muscle in the Flesh Builder from two transforms and a radius. `activations` on the body drives it, or tick `lengthBasedActivation`.
Select a running body and tick the gizmo options to see its tetrahedra, bone-driven edges or fibers.

Not built: painting muscles and kinematic vertices in the scene, and a debugger window.

TetGen `.node`/`.ele` and Gmsh 2.2 ASCII `.msh` files import as tet-mesh assets; pick one in the builder to use its tetrahedra.
