# AGES Wind

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Wind sources and forces, bone wind for instanced foliage and a procedural foliage ecosystem, over the `ages_wind` native library.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`).

## Quick start

1. Build the library and bindings: `scripts/gen_bindings.py`, then `scripts/build.sh all release --install`.
2. **Tools > AGES > Wind > Create Sample Scene** makes a grass species, an ecosystem and a scene under `Assets/AgesSamples/Wind`.
3. Press Play. Select the force and press **Fire event**.

## Components

| Component | What it does |
|---|---|
| Wind World | One per scene. The global wind blows along its forward axis; it runs the simulation jobs and owns the bone buffers. **Speed Change Rate** limits how fast the speed may change (10 m/s per second, so a jump in Speed eases in); 0 follows Speed exactly. Plants and characters read the same speed, so a low limit also flattens short gusts. |
| Wind Source | Adds directional or point wind. Wind Zone Bridge drives one from a Unity `WindZone`. |
| Wind Force | Radial, directional, swirl or cone pressure, continuous or as events (`Fire()`). |
| Wind Vortex | A tornado: air swirls round its up axis (fastest at the core radius, slower further out), flows in and rises near the core. Characters feel it through `CharacterWind`, code reads `WindVortex.Sample(position)`, and it drags loose Rigidbodies towards the air's velocity, so light things are pulled in and lifted while heavy ones stay. Plain C#: no Wind World needed. Turn off **Push Bodies** where another machine owns the physics. |
| Wind Capsule | Pushes plants out of its way. |
| Wind Velocity Volume | A grid of velocities from your own data. |
| Foliage Renderer | Draws the instances of one species, skinned from the bone buffer. |
| Foliage Patch | Grows a Foliage Ecosystem over tiles and drops it onto colliders. |

## Make Foliage Sway (plants in an existing scene)

One click makes the plants of a scene sway in its wind, with no cooking and no species asset.

- **Menu:** `Tools > AGES > Wind > Make Foliage Sway` finds every plant in the open scenes and makes it sway (one Undo step). `Tools > AGES > Wind > Revert Foliage Sway` undoes it. The same commands are in `Window > AGES > Wind > Foliage Sway` (also on the Hub's AGES Wind row, "Make Foliage Sway..."), in `GameObject > AGES > Wind` for the selection, and in the MeshRenderer context menu.
- **What counts as a plant:** a mesh renderer with a URP Lit material that is named like a plant (plant, leaf, ivy, flower, foliage, bush, shrub, fern, vine and similar), or whose object name says so and that is cut out or two-sided, or that is cut out, two-sided and made of many small triangles (leaf cards). Chains, fences, grates, banners and opaque pots are left alone. Transparent materials and custom shaders are skipped with a message.
- **How it sways:** the leaf materials are replaced by copies on `AGES/Wind/Foliage Sway Lit` (URP Lit with the same properties; the copies are saved under the AGES data folder and shared by every plant using the material). The vertex shader bends each vertex by its height inside the plant's bounds (the base stays still, the top moves most) and adds leaf flutter. The wind comes from one shared value per frame, so the cost is a few ALU per vertex in the forward, GBuffer, shadow, depth and depth-normals passes and one wind sample on the CPU. Nothing is simulated per plant.
- **Defaults by size:** potted plants and flowers (under 1.5 m) lean and flutter; shrubs (taller) bend near the top; ivy and climbers (by name, or tall and flat) mostly flutter. Each plant gets an `Foliage Sway` component with the numbers (strength, lean, stiffness, flutter, frequency) to adjust.
- **One wind for plants and cloth:** the plants follow the stronger of the Wind World and the Cloth Wind at the plants (they are not added, so a scene with both does not blow twice as hard). With a Cloth Wind in the scene the plants move with the banners; when the scene has neither, the tool adds a Wind World with a directional Wind Source.
- **Virtual geometry:** virtual geometry cannot bend, so a plant that it draws is switched off in virtual geometry (its Virtual Geometry Renderer is disabled) and draws as an ordinary mesh with the sway material. Revert switches it back on. Alpha-tested materials are not converted by virtual geometry's automatic setup anyway, so most leaves are ordinary meshes already. The tool says in its summary how many plants it took away from virtual geometry.
- **Bone wind:** not used by this tool. Bone wind needs a cooked species and instanced skinned foliage (grass, trees from a Foliage Patch or Foliage Renderer); a placed plant mesh is cheaper and looks right with the shader sway. Trees taller than a few meters should be made into a Wind Species and drawn by a Foliage Renderer.
- **Strength by wind speed:** the motion grows with the wind speed to the power 0.6, so a calm 0.3 m/s moves a potted plant about 2 cm at the top and the leaves a few millimeters (gentle, barely noticeable), 5 m/s gives the full default.
- **Batching:** a plant that is marked Batching Static is switched off for batching (its static flags come back on Revert), because a batched mesh cannot take its own bounds.
- **Cost:** about 40 ALU per vertex in each pass. A scene with 10,000 plant vertices adds well below 0.1 ms at 1080p on a desktop GPU; the Sponza measurement is in `docs/systems/wind/DESIGN.md`.
- **Limits:** the shader has no motion-vector pass, so swaying leaves have no per-object motion vectors (camera motion only); leaves of one mesh all use the height of the whole renderer, so a mesh made of several far-apart plants bends as one tall plant (split it or lower the Strength).

## Species

Create **AGES > Wind > Wind Species**. Give it a prefab with a skinned mesh, or a plain mesh that gets a chain of bones up its local Y axis, then press **Cook**. Bones join the first group whose name pattern they contain.

## Debugger

**Window > AGES > Wind > Wind Debugger** shows the shared and per-instance tracks, the budget and the wind at the scene view's pivot.

## Batch checks

`-executeMethod Ages.Wind.Editor.Validation.WindValidation.Run` checks struct layouts, cooks a blade and drives the library. It does not check rendering, hot-swap or editor windows yet.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Wind**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub. Generated assets go to the AGES generated-files folder (`Wind`, see Project Settings > AGES).

| Preset | Wind |
|---|---|
| Gentle Breeze | 3 m/s, soft slow gusts. |
| Steady Wind | 8 m/s, moderate gusts. |
| Storm | 18 m/s, violent gusts, heavy turbulence. |

Each reuses or adds the wind world and adds a directional source along its forward axis.

## Limits in this version

- Continuous force strength is not delayed by distance (`history_samples`, `propagation_compression` have no effect). Events do travel.
- Plants bend, they do not twist. No directional aerodynamics.
- No dedicated species or ecosystem windows, no Shader Graph node, no gizmo handles.
- URP only; one shader, `AGES/Wind/Foliage Lit`.
