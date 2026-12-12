# AGES Dynamic Global Illumination

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

One bounce and more of dynamic diffuse lighting for URP: a surface cache of mesh
"cards", a world radiance cache and screen-space probes.

## Setup

1. Add **AGES Global Illumination** to the URP renderer asset. The renderer must
   be Deferred for the result to be composited.
2. **GameObject > AGES > Global Illumination > GI World** (one per scene).
3. Select the meshes that should give and receive bounce light and run
   **Tools > AGES > Global Illumination > Add Selection**.
4. Open **Window > AGES > Global Illumination > Debugger** to see what is missing.

## Assets

- **GI Card Set** (Assets > Create > AGES > Global Illumination): the baked
  capture boxes of one mesh. Optional in the editor; needed in players when the
  mesh is not readable.
- **GI Quality**: memory and per-frame budgets and the shading settings.

## Scripting

- Cards are re-captured a few at a time, so material changes show up on their own.
  `AgesGIWorld.Active.RecaptureAll()` after a large change shows it at once, within
  the per-frame budget.
- `AgesGIWorld.Active.InvalidateLighting()` after lights jump.
- `AgesGIWorld.DistanceFieldsRequested`: supply up to four distance field
  volumes per camera.

## Limits

- Without distance field volumes, world-space rays only reach the sky, so closed
  rooms are too bright. Screen-space rays still work.
- Card captures read the base colour, base map, emission colour and emission map
  of URP and legacy material properties. Other shaders capture as white.
- Skinned meshes and terrain are not supported.
- Orthographic, preview and reflection cameras get no GI. Every other camera
  keeps its own caches (about 300 MB of capture atlases and depth each at the default 4096 size,
  plus the lighting atlases).
