# AGES Sky

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

A sky and atmosphere, exponential height fog, froxel volumetric fog, volumetric clouds and local fog volumes for the
Universal Render Pipeline (URP 17, RenderGraph), with the light they give the scene.

## Quick start

1. **Tools > AGES > Sky > Create Default Sky.** This adds a *Sky Environment* with an atmosphere and height fog,
   makes the scene's directional light the sun, and adds the **AGES Sky** feature to the active URP renderer.
2. Open **Window > AGES > Sky > Sky** (Ctrl/Cmd+Shift+K) and move the time-of-day slider.

The camera needs no special setup. Post-processing with tonemapping is recommended, since the sun disc is very bright.

## Components

| Component | What it does |
|---|---|
| Sky Environment | One per scene: quality, exposure, ambient and reflections from the sky. |
| Sky Atmosphere | Planet, air, haze and ozone. Its position places the planet. |
| Height Fog | Two layers of exponential fog, optionally volumetric. Its height is the fog's base. |
| Local Fog Volume | A sphere of fog; its size is 5 m times the object's largest scale. |
| Volumetric Clouds | A ray-marched cloud layer with shadows on the atmosphere and fog. |
| Sky Light (Sun or Moon) | On a directional light: the atmosphere decides its colour and intensity. |

A new Height Fog starts gentle (0.0005 per meter) so a courtyard or street 20 to 50 m across stays crisp and only the far distance hazes. The original's default, 0.002 per metre, is meant for landscapes, and a number copied from the original's 0.02 default and typed into the per-metre field is ten times too much. When the fog would hide a quarter of the view in a small scene, the inspector warns and **Make crisp** puts the density back.

Values start from the library's defaults; the **Defaults** button in each inspector restores them.

## Exposure and light units

The default sun is 10 lux with exposure 1, which suits URP's usual light intensities. For a physical sun
(about 120 000 lux) set the environment's exposure to **Physical** with an EV100 near 15.

The sun's `Light.intensity` is set to *illuminance at the ground × exposure ÷ π*, because URP's diffuse term has no
1/π; a surface and the sky above it then agree.

## Ambient light and reflections

The sky is captured into a 64² cubemap whenever it changes enough, turned into spherical harmonics
(`RenderSettings.ambientProbe`) and prefiltered into `RenderSettings.customReflectionTexture`. The scene's own values
are put back when the environment is disabled and while the scene is saved.

The capture sees the clear atmosphere only, so **Ambient Fill** (on the Sky Environment, on by default) adds what
it misses before the probe is written (`AgesSkyEnvironment.EffectiveAmbientProbe`; the capture alone stays in
`AmbientProbe`):

- **Overcast.** Under the covered fraction of the sky (the Volumetric Clouds coverage) the clear sky is replaced by a
  CIE overcast dome, brightest overhead, lit by every light through the cloud deck. The deck lets through
  `1 / (1 + 0.75 tau (1 - g))` of the light (two-stream diffuse transmittance), with `tau` = density × layer
  thickness × 0.5: about half for a 1 km deck at 0.02/m, about 5% for a 6 km storm at 0.04/m.
- **Scene lights.** Directional lights that are not AGES Sky Lights (a moon added as a plain light) get the skylight
  a clear sky would scatter from them: about 13% of their light on the ground at high elevation, brighter towards
  the light, nothing once they are below the horizon.
- **Night sky.** Airglow and starlight, 0.002 lux on a clear moonless night (scaled with the 10 lux sun in Fixed
  exposure).
- **Ground bounce** from below the horizon (albedo 0.15).

With no cloud, only AGES Sky Lights and the night sky below visibility, the probe is the capture unchanged.

## Player builds

`SkyShaderBuildGuard` fails a player build when an AGES Sky shader does not compile or the shader compiler times out
on it, and names the shader and pass: Unity would otherwise ship the player with the shader unsupported, and that
player draws no sky, clouds or fog. `SkyCompositeCompileTests` compiles every variant of the composite passes for
Vulkan with Unity's compiler and fails past 90 s for one variant.

## Transparent materials

Opaque surfaces and the sky are fogged by the renderer feature. Transparent shaders add it themselves:

```hlsl
#include "Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl"
color.rgb = AgesSkyApplyFog(color.rgb, input.positionWS);
```

In Shader Graph, add a **Custom Function** node in *File* mode with this file, name `AgesSkyFog`, inputs `PositionWS`
(Vector3, world) and `Color` (Vector3), output `Out` (Vector3).

## Sky color and the cloud horizon

A new atmosphere starts with a bluer Rayleigh color and more ozone than the library's physical Earth values. Under a tonemapper the physical values read as a pale, washed blue-grey; the new defaults give a deeper blue overhead that fades to a pale band at the horizon, and a warm pink-orange sunset. Only an atmosphere created from the defaults changes: a scene that already holds its own values (including a hand-tuned haze) is not touched. The values are in `SkyColor`; to get the old look, set **Rayleigh Scattering** to (0.175, 0.41, 1.0) and the ozone **Absorption Scale Per Km** to 0.00188.

The clouds use two coverage maps of different size, turned against each other, and bend the shape lookup with them, so the cloud cells no longer line up in rows that converge on the horizon. This costs one more 2D texture read per cloud sample and no extra 3D reads: 0.46 ms before and 0.55 ms after for a broken-cloud horizon view at 1600x900 on an integrated Radeon 8060S.

## Quality

Pick a preset on the environment (Desktop, Low-end, LUT only, Cinematic) or create a **Sky Quality** asset
(Assets > Create > AGES > Sky > Quality) to edit individual values, with per-platform replacements.

## Paste component text

**Tools > AGES > Sky > Paste component text…** reads settings copied as `Key=Value` lines from a sky atmosphere,
height fog, cloud, local fog volume or directional light component and converts units (centimetres to metres,
Z up to Y up, linear and 8-bit colours to the inspector's colours). Keys it does not know are listed.

## Debugger

**Window > AGES > Sky > Sky Debugger** shows each camera's look-up tables and volume slices, the passes that ran and
their GPU timings.

## Batch checks

```
Unity -batchmode -quit -projectPath . -executeMethod Ages.Sky.Editor.AgesSkyValidators.RunAll -logFile sky.log
```

prints `AGES-PASS` or `AGES-FAIL` per check. `Ages.Sky.Editor.SkyBatch.Run` (without `-quit`) also rebuilds the
sample, records its video frames in Play mode (TAA and the histories run as in a game) and captures the
windows.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Sky**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub. Generated assets go to the AGES generated-files folder (`Sky`, see Project Settings > AGES).

| Preset | Look |
|---|---|
| Clear Day | High sun, deep blue sky, a few small clouds. |
| Sunset | Sun on the horizon, hazy warm sky, broken clouds. |
| Overcast | Grey even sky under thick cloud, soft light. |
| Night | Sun well below the horizon, exposure raised. |
| Morning Mist | Low sun and thin volumetric mist. |
| Dense Fog | Thick fog under a dim sun. |
| Fog Bank | A local fog volume to move and scale. |

## Limits in this version

- Temporal Anti-aliasing on the camera (it needs Post Processing on) gives the smoothest clouds. The cloud
  ray march is jittered each frame; the cloud reconstruction already averages that jitter over about nine
  traces per pixel (an AGES addition: Unreal leaves it to TSR), so cameras without TAA show clean clouds too.
- Cloud quality (Low, Medium, High, Cinematic) is a dropdown on the Volumetric Clouds component. High is the engine's own default (the Desktop preset); lower levels trace fewer samples per ray, higher ones more. "Same as quality settings" leaves it to the quality asset. Clouds look grainy when the image has not settled: the reconstruction needs about 48 frames of a still camera, so the editor repaints the Scene and Game views until it has (it stops by itself). A higher level or Cinematic reduces noise further. Cinematic traces every pixel with no history to average over, so its noise pattern is kept steady and the Noise filter (an edge-preserving blur that keeps cloud edges and building outlines sharp) is raised to at least 0.85; the filter costs about 0.05 ms at 1080p on High (half resolution) and about 0.3 ms on Cinematic, which filters every pixel (measured on an integrated GPU; discrete GPUs are faster). The Noise filter slider on the Volumetric Clouds component sets the strength (0 is off); picking a level sets the slider to that level's default.
- Point and spot lights light the clouds when the quality asset has the cloud flag Local Lights (off by
  default, as in Unreal): up to 16 of URP's visible lights, without their shadows.
- A new sun casts no cloud shadows: turn on Cast Cloud Shadows on its AGES Sky Light.
- Cloud shadows reach lit surfaces through the sun's light cookie, taken at ground level: surfaces high above
  the ground are shadowed as the ground below them is, and a cookie of your own turns them off.
- Clouds are not part of the captured reflections. The ambient light gets them through Ambient Fill as an overcast dome, not their shapes.
- Option sets (cloud, quality and similar flags) show as one named toggle per option. Long setting names are shortened in the inspector; hover a label for its full name. All four cloud aerial perspective distances default to 0, as in the original.
- Point and spot lights do not scatter in the volumetric fog yet (the clouds have them).
- Unmodified URP transparent shaders get only URP's own fog.
- The sky is drawn after opaque geometry, before transparents; camera stacks draw it per camera.
- The library runs in a 1 unit = 1 m, Y up space.
