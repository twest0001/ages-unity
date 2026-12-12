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
| Wind World | One per scene. The global wind blows along its forward axis; it runs the simulation jobs and owns the bone buffers. |
| Wind Source | Adds directional or point wind. Wind Zone Bridge drives one from a Unity `WindZone`. |
| Wind Force | Radial, directional, swirl or cone pressure, continuous or as events (`Fire()`). |
| Wind Capsule | Pushes plants out of its way. |
| Wind Velocity Volume | A grid of velocities from your own data. |
| Foliage Renderer | Draws the instances of one species, skinned from the bone buffer. |
| Foliage Patch | Grows a Foliage Ecosystem over tiles and drops it onto colliders. |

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
