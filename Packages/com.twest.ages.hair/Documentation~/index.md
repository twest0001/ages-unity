# AGES Hair

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

1. Import a `.hair` file, or select a mesh and run `Tools > AGES > Hair > Create Hair On Selected Mesh`.
2. Create `AGES/Hair/Binding` for a skinned mesh and press **Cook**.
3. Put `AgesHair` on the renderer's GameObject and assign the groom and binding.
4. Add `AgesHairCollider` to the head and shoulders.

## Level of detail

The projected height of the groom on the main camera (the Scene view camera
outside Play mode) sets how many strands are drawn and how wide, and stops the
simulation when the groom is very small. `AgesHair.lodBias` shifts it. All
cameras share the result.

## Limits

- Rendering is a forward pass and a plain shadow-map pass: no motion vectors, depth passes or deep shadows.
- Blend shapes do not move hair roots.
- Roots are skinned on the CPU from the bone matrices.
- Transforms must have a uniform scale.
- The groom is authored in the renderer's mesh space: put `AgesHair` on that GameObject.
- Groom Editor and Hair Debugger windows are not written yet.

## Demo

The repository (not the package) has `Assets/AgesSamples/Hair`, which builds a mannequin head with long hair in code. Record it with
`-executeMethod Ages.Samples.Hair.EditorTools.HairDemoRun.Run` (see the file header).
