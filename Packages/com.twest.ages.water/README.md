# AGES Water

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Oceans, lakes and rivers, Gerstner waves, water queries and buoyancy for Unity (URP). The simulation is the `ages_water`
native library; this package is its binding, components and editor tools.

Licences: `NOTICE.md`. Design: `docs/systems/water/DESIGN.md` in the repository.

**Status:** built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). The water is drawn by `AgesWaterSurface` and the AGES Water renderer feature (waves, shading, underwater pass; checked on Vulkan on Linux). Known gaps: `docs/STATUS.md`.

## Tuning light floats

Pontoon damping (default 1000 N per m/s) resists only rising, which suits heavy vehicles. A light float in waves rides low
or sinks: lower `damping` and `damping2`, and turn `drag` on so that pitch and roll are damped.
Where the ground under a lake is above the water plane, the water depth there is the spline point's `depth`; keep it near
zero where the outline runs onto a beach, or full waves are drawn over the land.

## Use

1. `GameObject > AGES > Water > Lake` (or Ocean, River). A Water Manager and a Water Surface are added to the scene.
   The URP renderer needs the **AGES Water** feature, and the URP asset the depth and opaque textures: the inspector
   and `Tools > AGES > Water > Validate All` offer a fix for each.
2. Edit the outline with the **Edit spline** button: drag points, Ctrl+click a segment's middle dot to add one, Delete to
   remove one. Handles set depth, flow speed and, on rivers, width.
3. Waves (oceans and lakes): `Assets > Create > AGES > Water > Wave Set`, and assign it. Colour, foam and ripples:
   `Assets > Create > AGES > Water > Water Material Profile`, assigned to the Water Surface (or a body's Material Profile).
4. `GameObject > AGES > Water > Floating Box`, or add `AGES/Water/Buoyancy` to a Rigidbody or an AgesBody.
5. `Tools > AGES > Water > Validate All` lists problems; inspectors offer fixes.

From code: `AgesWaterManager.Instance.TrySample(position, true, out var sample)`, or `QueryAsync` for many points.

**Flow Volume** (`AGES/Water/Flow Volume`) is water that needs no native library: a box or elliptical basin with a flat
surface at **Level** (animate it for a rising flood) and a **Flow** current that is weaker at the edge. It pushes loose
Rigidbodies with buoyancy, the current and water drag (turn off **Push Bodies** on machines that do not own the physics),
and `AgesFlowVolume.SampleAll(position, out var s)` gives the surface height, depth and current for characters and AI.
The object's position is the middle of the basin floor; only its yaw counts. Water Query uses Flow Volumes where no water
body covers the point.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Water**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub. Generated assets go to the AGES generated-files folder (`Water`, see Project Settings > AGES).

| Preset | Body |
|---|---|
| Calm Lake | A 60 m lake with small ripples and clear blue-green water. |
| Open Ocean | A large ocean with long swells and foam on the crests. |
| Winding River | A 120 m river that bends across the scene, flowing at 2 m/s. |

Each creates its own waves and material profile assets and adds the water manager and surface when the scene has none.

