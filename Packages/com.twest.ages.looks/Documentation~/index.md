# AGES Storm Looks

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

A **look** is a set of lighting, sky, fog and post-processing numbers. A **look set** gives one look to each kind of storm phase.
The **Look Blender** follows the storm director and blends from the current phase's look to the next one's while the phases cross
fade, so the picture changes smoothly from a calm afternoon to a dark peak and on to a dusk aftermath.

## Set up in one click

`GameObject > AGES > Storm Looks > Storm looks` (or the Hub's **Set up**) adds a **Look Blender** with a default look set saved under
`Assets/AGES/Storm Looks/` and a **Lights Restore**. Then mark your house lights with
`GameObject > AGES > Storm Looks > Mark lights as house lights`.

## What a look changes

Every number multiplies or offsets what the scene already has: 1, white or 0 means "as authored", so a look works on top of any sky.

| Group | Fields |
|---|---|
| Sun | intensity, tint, optional sun height and compass direction |
| Sky and fog | sky tint, cloud tint, fog density, fog tint |
| Exposure and grade | exposure (EV), saturation, contrast, temperature, color filter, vignette, bloom |

Sun, sky, cloud and fog changes go to the AGES sky components. Exposure, grade, vignette and bloom go through a global URP volume the
blender owns (priority 100, set on the blender). Everything is put back when the storm preview ends or the blender is disabled.
When only one of two blended looks sets the sun's angle, the sun glides between the scene's own angle and the look's.

## The default looks

| Phase kind | Look |
|---|---|
| Calm or preparation | **Calm afternoon**: warm, bright, a little punch |
| Build-up | **Heavy build-up**: sun fading, grey-green sky, thickening fog |
| Landfall peak | **Dark peak storm**: sun at 16%, cold desaturated grade, dense spray, strong vignette |
| Eye | **Hurricane eye, blue sky**: high bright sun, deep blue sky, clear air |
| Back wall | **Back wall**: dark again, greener |
| Aftermath | **Dusk aftermath**: low orange sun, warm clouds, windows glowing, strong bloom |

Edit any look in its Inspector (**Preview in scene** shows it at once) or swap them in the Storm Looks window.

## Lights come back on

Mark lights with **House Light** (`street` name, its lights, and optional glowing window renderers). A **Lights Restore** then:

- switches houses off at random moments over a second or two when the director says **Power goes out**,
- on **Power comes back** brings streets back one after another, starting nearest the *origin* (a power station, or the middle of the
  houses), each house flickering on; houses without a street name are grouped into blocks,
- raises `StreetRestored(name, houses)` per street and `Completed` at the end,
- shows the right state when you scrub the storm: dark at the peak, partly back early in the aftermath, all lit at the end.

Call `PowerOut()`, `BeginRestore()` and `ResetToPowered()` yourself if you do not use the director. Glowing windows need Emission enabled
on their material; the helper sets `_EmissionColor` per renderer without changing the material.

## Preview in the editor

**Window > AGES > Storm Looks > Storm Looks**: preview each phase's look, edit it, play the power cut and the wave, see how long the
restore takes. **Stop preview** puts everything back; it is also done before a save or a Play mode change.

## Performance

Looks only change values that already exist: no extra render passes. The post-processing volume adds color adjustments, white
balance, vignette and bloom (one global volume). The blender skips work when the blended look has not changed. Measured at
1920x1080 in the showcase scene (42 lit houses, clouds, rain), edit-mode render with a GPU wait each frame:
see `docs/storm-tools-performance.md`.
