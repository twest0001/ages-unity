# AGES Storm Director

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

The storm director plays a **Storm Timeline**: a list of phases, each one moving the weather from one set of values to another.
It drives the AGES sky, clouds, wind, rain, lightning and flood water, and tells your game what is coming through events.
It is general purpose: any game with weather can use it.

## Set up in one click

`GameObject > AGES > Storm Director > <storm type>` (or the Hub's **Set up** for AGES Storm Director) adds:

- a **Storm Director** object with a **Storm Timeline** saved under `Assets/AGES/Storm Director/`,
- a **Storm Precipitation Driver** and a **Storm Lightning Driver** (always),
- a **Storm Sky Driver** when the scene has AGES volumetric clouds, a **Storm Wind Driver** when it has an AGES wind world and
  a **Storm Water Driver** when it has AGES water bodies.

The Inspector shows a fix button for anything missing (no timeline, no driver for a system the scene has).

## Storm types

| Type | What it is | Length |
|---|---|---|
| Thunderstorm | Rain, gusts, frequent lightning, power cut at the peak | about 9 min |
| Gale | Violent wind, little rain | about 8 min |
| Hail | Hail squall with some lightning | about 8 min |
| Ice storm | Freezing rain and sleet, dark and cold, power cut | about 9 min |
| Flood | Steady heavy rain, water rises about 2.6 m and stays high | about 11 min |
| Hurricane | Outer bands, eyewall, **eye** (calm, blue sky), **back wall** with the wind from the other side, aftermath | about 14 min |

Pick one in the Storm Director window or on the timeline; every phase stays editable.

## Phases

Each phase has a kind (Calm or preparation, Build-up, Landfall peak, Eye, Back wall, Aftermath), a duration, values at its start
and end, an ease curve, what falls (rain, hail, ice and sleet), a crossfade into the next phase and an optional power event
(power goes out, power comes back).

Values: wind speed (m/s), gustiness, wind direction (degrees), precipitation (0 to 1), cloud coverage, cloud density, lightning per
minute and flood water level (m).

## Gusts, lightning and seeds

Gusts and lightning are **scheduled up front** from the seed: the same timeline and seed give the same gust and strike times on
every machine, and scrubbing back and forth shows the same storm. Change the seed on the timeline, or give a scene its own with
**Use timeline seed** off on the director. A gust rises over a quarter of its length, peaks and falls away; its peak and its
direction offset come from the schedule.

## Events for other systems

```csharp
var storm = StormDirector.Active;
storm.GustCountdown += (gust, secondsLeft) => ui.ShowGustWarning(secondsLeft); // 5, 4, 3, 2, 1, then 0 as the gust begins
storm.GustStarted   += gust => camera.Shake(gust.Peak);
storm.PhaseStarted  += (phase, index) => music.Play(phase.kind);
storm.PowerChanged  += power => { /* Out or Restore */ };
storm.Strike        += strike => { /* flash: strike.AzimuthDeg, strike.DistanceM */ };
storm.Thunder       += strike => { /* thunder arrives: distance / 343 m/s after the flash */ };
storm.StormFinished += () => game.EndRound();
```

`StormDirector.State` gives the current phase, blend and values (with the gust applied), and `NextGust` the next scheduled gust.
`Play()`, `Pause()`, `Stop()`, `Scrub(seconds)` and `timeScale` control the clock. The countdown length is *Countdown seconds* on the
timeline's gust settings.

## Drivers

Every driver follows the first director (or the one you assign), applies the storm in Play mode or editor preview and puts the
scene back afterwards.

| Driver | Moves | Notes |
|---|---|---|
| Storm Sky Driver | cloud coverage, density and drift | restores the authored clouds |
| Storm Wind Driver | wind world speed, amplitude, turbulence and direction; optional wind sources and a Unity wind zone | gusts raise turbulence; while it drives, the wind world has no speed change limit (**Speed Change Rate** 0), so gusts and scrubs reach full speed |
| Storm Precipitation Driver | one particle system above the camera: rain, hail or ice and sleet | fixed cost, no collision, about 5500 particles per second at most |
| Storm Lightning Driver | a flash light from the strike's direction, optional thunder audio delayed by distance | `Flashed` event for camera shake |
| Storm Water Driver | AGES water bodies (height offset) and plain objects (a flood plane) | `scale` multiplies the level |

Write your own by deriving from `StormDriver` and overriding `Apply` and `Restore`.

## Preview in the editor

Open **Window > AGES > Storm Director > Storm Director**:

- the timeline strip shows the phases, gust ticks and power events; drag it to scrub,
- **Play** previews the storm live in the scene view, **End preview** puts the clouds, wind, water and rain back,
- the overview plot shows wind, rain, clouds, lightning and flood over the whole storm,
- live values list the phase, wind, the next gust countdown, precipitation, clouds, lightning and flood level,
- the timeline asset is editable below (phases, gusts, lightning), and the storm type dropdown rebuilds the phases (undoable).

The preview is undone before a save, a Play mode change, a script reload or a scene change, so it never reaches a saved scene.

## Tests

`Packages/com.twest.ages.storm/Tests/Editor`: presets, smoothness, seeded schedules, every event, drivers (water, rain, hail and
ice, lightning, wind sources), the window, inspectors and setup. Run them in the Test Runner (Edit Mode).

## Performance

The precipitation driver is the only per-frame renderer: one particle system with a fixed particle budget. Clouds are only sent to
the library when coverage, density or drift change visibly, and every driver skips work while nothing changes. See the Storm
Looks page for measured frame times.
