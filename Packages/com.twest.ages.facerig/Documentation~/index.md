# AGES Face Rig

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Quick start

1. `Tools > AGES > Face Rig > Create Sample Scene` makes a generated head with a small rig.
2. Open `Window > AGES > Face Rig > Control Board`, pick the face, turn on **Preview**, move the sliders.
3. In Play mode the face is evaluated every frame after animation.

## Parts

| Part | What it does |
|---|---|
| `FaceRigDescription` | A rig built in code: controls, correctives, pose drivers, joint matrices, blend shape bindings, maps, LODs. `Cook()` gives a blob. |
| `FaceRigAsset` | The cooked blob and its names (`SetBlob`). |
| `Face Rig` component | Binds a rig to bones, blend shapes and material properties by name. **Auto-bind** captures the bind pose. |
| Apply mode | `OnBindPose` (default): the scene's bind pose plus the rig's deltas. `Absolute`: the rig's neutral plus the deltas. |
| Controls | `SetRaw` / `SetGui` from script, `ApplyCurves` (name ids and values from an animation system), or animate the `controls` array in an AnimationClip. |
| Control Board | Sliders with search, preview, reset, undo, pose files, and keys into a clip. |
| Debugger | Live values per stage, joints and shapes kept per LOD, evaluate time. |

## Units

Authored rigs are in Unity's space: parent-relative metres; rotation outputs in radians (`q = qz * qy * qx`); scale outputs are added to the bone's scale. Blend shape weights come out 0..1 and are applied as 0..100.

## Not included

- No importer for rig files from other tools.
- Networks are not built. The twist/swing evaluator is written, but a rig cannot describe setups yet, so no rig runs it.
- Pose drivers are built in code only: there is no editor for solvers or poses.
- Sample assets are not committed; the Create Sample menu item writes them.
