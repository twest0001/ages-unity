# AGES Dynamic Global Illumination

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

One bounce and more of dynamic diffuse lighting for URP: a surface cache of mesh
"cards", a world radiance cache and screen-space probes.

## Setup

1. Add **AGES Global Illumination** to the URP renderer asset. The renderer must
   be Deferred for the result to be composited.
2. **GameObject > AGES > Dynamic Global Illumination > GI World** (one per scene).
3. Nothing else is needed: a new GI World has **Automatic objects** on, so every
   enabled mesh renderer in the scene takes part and stays current as objects are
   added, removed or changed. Put **GI Opt Out** on a renderer (or a parent) to leave
   it out; use the layer mask, the minimum size and **Static only** (editor) to narrow
   the set. With Automatic objects off, add GI Objects by hand with
   **Tools > AGES > Dynamic Global Illumination > Add Selection** or **Add All Scene Meshes**.
   **Tools > AGES > Dynamic Global Illumination > Set Up All Scenes** adds a GI World to every
   scene of the project.
4. Open **Window > AGES > Dynamic Global Illumination > Debugger** to see what is missing. Each
   problem has a button that fixes it (add the renderer feature, switch to Deferred,
   create the quality asset, set up distance fields); **Fix all** runs every fix of
   errors and warnings as one undo step.

Generated files (card sets, quality assets) go to `Assets/AGES/GI/` or, for data that
belongs to one scene, to a folder next to that scene. The root is set in
**Project Settings > AGES > Generated files**.

## Assets

- **GI Card Set** (Assets > Create > AGES > Dynamic Global Illumination): the baked
  capture boxes of one mesh. Optional in the editor; needed in players when the
  mesh is not readable.
- **GI Quality**: memory and per-frame budgets and the shading settings.

## Scripting

- Cards are re-captured a few at a time, so material changes show up on their own.
  `AgesGIWorld.Active.RecaptureAll()` after a large change shows it at once, within
  the per-frame budget.
- `AgesGIWorld.Active.InvalidateLighting()` after lights jump.
- `AgesGIWorld.DistanceFieldsRequested`: supply up to four distance field
  volumes per camera. When the Distance Fields package is installed, the **Distance
  Field Bridge** component does it for you (the inspector's "Set up distance fields"
  button adds it, a Distance Field World and occluders). GI does not depend on that package.

## Limits

- Without distance fields, rays that leave the screen only reach the sky, so closed
  rooms are too bright. Screen-space rays still work. Install the Distance Fields package
  and press "Set up distance fields" in the GI World inspector.
- Card captures read the base colour, base map, emission colour and emission map
  of URP and legacy material properties. Other shaders capture as white.
- Skinned meshes and terrain are not supported.
- Orthographic, preview and reflection cameras get no GI. Every other camera
  keeps its own caches (about 300 MB of capture atlases and depth each at the default 4096 size,
  plus the lighting atlases).
