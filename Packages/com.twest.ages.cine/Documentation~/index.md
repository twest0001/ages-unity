# AGES Cinematics

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Cinematic sequences: keyed tracks and sections, blending, nested sequences, events, camera cuts, animation and audio, and restore when playback ends. The evaluation is a native library (`ages_cine`); this package is the Unity side.

## Use

1. Create a sequence: **Assets > Create > AGES > Cinematics > Cinematic Sequence**.
2. Add a player: **GameObject > AGES > Cinematics > Cinematic Player**, and assign the sequence.
3. Give every binding of the sequence a scene object (or a prefab, for spawnable bindings). The inspector lists what is missing and can add the entries.
4. Enter Play mode. The inspector and **Window > AGES > Cinematics > Cinematic Debugger** have Play, Pause and Stop.

## What a track drives

| Track | Applied to |
|---|---|
| Transform | the bound object's local position, rotation (degrees) and scale |
| Activation, Visibility | active state; renderers enabled |
| Animation | the object's Animator through a playable graph, or the clip sampled directly without one |
| Audio, Audio Trigger | audio sources the player creates |
| Camera Cut | the bound camera is enabled in place of the main camera (hard cut for now) |
| Event | the player's **Event Fired** event, with name, integer and float |
| Float, Double, Vector, Color, Bool, Integer, Byte, Name | a component on the object that implements `ICinematicPropertyTarget` |

## Time

Times are ticks at the sequence's tick rate (default 24000 per second). Ranges include the start tick and exclude the end tick.

## Not yet

A timeline editor window, drawing fade tracks (they are evaluated but nothing shows them), eased camera blends, animation layer masks and additive layers, light and material properties.
