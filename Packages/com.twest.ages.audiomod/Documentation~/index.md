# AGES Audio Modulation

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Modulate a sound

1. `Assets > Create > AGES > Audio Modulation`: a **Modulation Parameter**, a **Control Bus** that uses it, and a
   **Modulation Bank** that lists the bus.
2. `GameObject > AGES > Audio Modulation > Audio Modulation World`, and assign the bank.
3. Add **Modulation Destination** to an object, set `value` to the bus and choose the target (volume, pitch, filter
   cutoff or a mixer parameter).

A **Bus Mix** moves several buses together, a **Generator** (LFO, envelope or follower) drives a bus, and a **Patch**
combines buses into one value. List each in the bank.

## From code

```csharp
var world = AudioModWorld.Active;
world.ActivateMix(combatMix);
world.SetBus(musicBus, 0.4f, 0.5f); // normalised value, fade in seconds
if (world.TryRead(musicBus, out var value)) { /* this frame's value */ }
```

With the Audio Graph package installed, **Modulation To Graph Input** writes bus, patch or generator values into the
float inputs of an Audio Graph Source.

## Audio zones

`GameObject > AGES > Audio Modulation > Audio Zone`, then add **Zone Affected Source** to each AudioSource the zones should change. The
listener is `AudioModWorld.listener`, or the scene's AudioListener when empty.

Volume and low-pass are applied to those sources. Reverb, send and mixer override are not applied by the package: read
`AudioModWorld.ListenerState` (`reverb_id`, `send_id`, `override_id` and their levels) and set your mixer from it.

## Ambience

Create **Ambience Layer** assets and an **Ambience Palette** that lists them, add the palette to the bank, then add
**Ambience Player** to the scene and put the palette in `startPalettes`, or call `StartPalette` and `StopPalette`.

Audio zones change ambience voices (volume and low-pass) as they change any Zone Affected Source: the player adds the
component to its voices itself.

## Motor sound

Create a **Motor Model**, add **Motor Sound**, and give it one looping AudioSource per engine layer with its volume and
pitch curves over RPM. Set `throttle` and `brake` from your vehicle. Speeds come from `body`, or from `speed` without
one. `Window > AGES > Audio Modulation > Motor Lab` drives a model with sliders without a scene.

To duck the motor with a mix, put a Control Bus (or patch or generator) from the bank in **Volume Modulation**; it
scales every loop.

## Wave tables and analysis

- **Wave Table Player** plays a **Wave Table** asset through its AudioSource.
- **Audio Analyzer Tap** analyses the audio at its AudioSource or AudioListener (meter, loudness, LKFS, spectrum,
  pitch or onset). Read `Values`: `Info.rows` rows of `Info.stride` numbers, laid out as `ages_audiomod.h` describes.
- An **Audio Analysis** asset holds a whole clip analysed ahead of time: set the clip and kind, then choose
  **Analyze** in its context menu, or plot it in `Window > AGES > Audio Modulation > Audio Analysis`.

## Watching and hot swapping

`Window > AGES > Audio Modulation > Mixing Debugger` shows the live values.
