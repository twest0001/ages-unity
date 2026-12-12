# AGES Ephem manual

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Status: see the package `README.md`.

## Set up a day cycle

**GameObject > AGES > Ephem** adds a world (`AgesEphemWorld`) with a sun and a moon light. Settings that belong to
the level (place, date, clock, daylight saving, channels) live in a day profile asset
(**Assets > Create > AGES > Ephem > Day Profile**).

| World field | What it does |
|---|---|
| `profile` | The day profile |
| `sunLight`, `moonLight` | Rotated to the computed directions |
| `driveSunIntensity`, `driveMoonIntensity` | Turn off when something else sets the intensity, such as `Ages Sky Light` |
| `previewHour` | Time shown while not playing |

## Day Cycle window

**Window > AGES > Ephem**: pick a world, apply a city preset, scrub the timeline (marked with sunrise, noon and
sunset), see sun and moon elevation over the day, edit the profile and fix listed problems. Scrubbing sets the preview
hour in Edit mode and the clock in Play mode.

In the Scene view, the **AGES Day Cycle** overlay has a time slider, and selecting a world draws the sun and moon paths
and a north arrow.

**Window > AGES > Ephem > Day Cycle Debugger** shows the live Julian date, sidereal time, every body and the modifier weights.

## Channels

A channel is a named value over the day: a keyframed curve, a sine, or the linear sun angle. Add an `AgesDayBinding`
component to apply a channel to a light, ambient intensity, fog density, a volume weight, a material float or a
`UnityEvent<float>`.

## Modifiers

`AgesDayModifier` overrides channels, or holds the time of day, globally, inside its colliders, or for a time. A higher
priority wins; `blendDistance` and `blendTime` set how fast it takes over.

## Stars, planets and the moon

`AgesSkyDome` draws planet points, a moon billboard, and stars from your own CSV (**Assets > Create > AGES > Star
Catalog**). The header row names the columns `ra_deg`, `dec_deg` (J2000, degrees), `mag` and optionally `bv`. It needs
a point material.

## From code

```csharp
world.SetTime(18.5);            // local civil time, hours
var frame = world.Frame;        // sun, moon, apparent time, daylight saving
```

## Accuracy

The moon's age is a mean synodic month, good to about 14 hours. Dates before 1582-10-05 use the Julian calendar.
Results are not bit-identical across platforms, so synchronise the clock in networked games, not the sun vector.
