# AGES Face Rig

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Quick start

1. `Tools > AGES > Face Rig > Create Sample Scene` makes a generated head with a small rig.
2. Open `Window > AGES > Face Rig > Control Board`, pick the face, turn on **Preview**, move the sliders.
3. In Play mode the face is evaluated every frame after animation.

## Importing a .dna face file

1. Put the `.dna` file (binary, versions 2.1 to 2.8) in `Assets/`. It imports as a **Face Rig Asset**; the importer's inspector shows the file version, counts, and what of the file this build leaves out.
2. **Meshes**: `First Lod` (default) also builds a head sub-asset from the file's own meshes: a skeleton at the rig's neutral pose, skinned meshes with blend shapes named `<mesh>__<channel>`, and a bound **Face Rig** component. Drag it into a scene. `All Lods` adds a LOD Group. `None` keeps the rig only.
3. A head exported as FBX (bones named like the file's joints, morph targets `<mesh>__<channel>`): add **Face Rig**, set the imported rig asset, press **Auto-bind**. Keep Apply Mode on `OnBindPose`.
4. Wrinkle maps: a material float property named like the map (the part after the `.`, with or without a leading `_`, such as `head_wm2_browsDown_L`) receives the map weight.
5. Rig options: first LOD (the file's LOD that becomes LOD 0), LOD limit, and leaving out bones, blend shapes or maps.

From script: `FaceRigDna.Cook(bytes, options)` gives the blob for `FaceRigAsset.SetBlob`; `FaceRigDna.ReadMesh` reads a mesh; `DnaHeadBuilder.Build` builds the head at runtime.

## Expressions

**Face Expressions** (`AgesFaceExpressions`) takes the 52 expression weights of the common face-tracking set (`eyeBlinkLeft` … `tongueOut`, `FaceExpressionSet.Names`) and writes the raw expression controls (`CTRL_expressions.*`) of an imported rig each frame. Presets (Smile, Frown, Surprise, Anger, Sad, Disgust, Blink, Talk A, Talk O) give simple non-player character faces: `SetPreset("Smile", 0.8f)`, or `Set("jawOpen", 0.4f)`. Other raw controls stay free for animation.

## Head blending

**Face Head Blend** (`AgesFaceHeadBlend`) blends heads of one family (rigs cooked from files of the same layout, meshes of the same topology): list each head's rig, its meshes (one per renderer of the Face Rig, same order) and a weight, then `Blend()` (on start by default). The rig's numbers, the bones' neutral pose, the mesh positions and normals, and every blend shape's deltas are weighted averages. `FaceRigDna.Blend` and `AgesFaceHeadBlend.BlendMeshes` are the parts on their own.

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

- `.dna` layers not evaluated: neural network deformers, twist/swing, quaternion joint groups; the asset flags them.
- Textures and materials are not part of a `.dna` file; assign the head's material yourself.
- Networks are not built. The twist/swing evaluator is written, but a rig cannot describe setups yet, so no rig runs it.
- Pose drivers are built in code only: there is no editor for solvers or poses.
- Sample assets are not committed; the Create Sample menu item writes them.
