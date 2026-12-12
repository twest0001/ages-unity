# Many lights: manual

**Current state:** screen-space shadows only. The hardware ray path described below compiles but has never run, because Unity reported no inline ray tracing on the test machine. Treat it as untested.

Hundreds of shadowed point, spot and rectangle lights in URP, at a near-constant
cost per pixel. The method and its limits are in `DESIGN.md`.

**Licence.** The package is an independently maintained fork of Unreal Engine
systems; using it requires accepting the Unreal Engine EULA, including
royalties. See the package's `NOTICE.md`.

## Needs

- Unity 6000.7 with URP 17.7, renderer set to **Deferred** or **Deferred+**.
- A perspective camera. Compute shaders.
- For off-screen shadows, inline ray tracing (DirectX 12 or Vulkan hardware
  that supports it).

## Set up

1. On the URP renderer asset, **Add Renderer Feature > AGES Many Lights**.
2. Create lights with **GameObject > AGES > Many Lights > Point, Spot or Rect
   Light**, or convert the open scenes' lights with
   **Tools > AGES > Many Lights > Convert Unity Lights** (undoable; it disables
   each converted `Light`).
3. Open **Window > AGES > Many Lights > Debugger** to see setup problems, the
   counts of the last rendered camera and the debug views.

## Lights

| Field | Meaning |
|---|---|
| Intensity | candela, for every type |
| Range | metres; the light fades to nothing there |
| Inner / outer angle | spot half angles, degrees |
| Source radius, source length | size of the emitter: sphere, or capsule when the length is above zero. Larger gives softer shadows |
| Rect size | rectangle lights |
| Cast shadows | off: the light is never traced |

## Settings (on the renderer feature)

| Setting | Effect |
|---|---|
| Resolution, samples per pixel | where the cost is. Half resolution with 4 samples is the default |
| Max lights per cell, grid | lights beyond the limit in a screen cell do not light it; the strongest are kept. The debug view *Lights per cell* shows it |
| Min sample weight | lights dimmer than this are faded out and skipped |
| Max shading weight | lower: fewer bright speckles, and a little darker in places |
| Screen traces, hardware rays | the two shadow methods |
| Temporal, spatial, max frames | the denoiser. More frames: less noise, more lag |

## Limits

- Without hardware rays, only what is on screen casts shadows.
- Hardware rays treat every surface as opaque; procedurally drawn meshes are
  not in the acceleration structure.
- Noise is visible without temporal antialiasing; use URP's TAA or STP.
- No directional lights, light cookies or light profiles, no transparent
  surfaces, hair, volumetric fog or XR.
- GPU cost has not been measured.
