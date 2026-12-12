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
| Camera Cut | the bound camera is enabled in place of the main camera. When two cuts overlap and the later one eases in, the live camera's position, rotation and field of view move toward the other camera by its share of the weight, so the cut is a blend. The authored pose is put back every frame, so the cameras are never left moved |
| Fade | a full-screen cover in the player's **Fade Color** (black by default), drawn on top of the game view with the track's 0 to 1 value as its opacity. `CinematicPlayer.CurrentFade` reads it |
| Event | the player's **Event Fired** event, with name, integer and float |
| Float, Double, Vector, Color, Bool, Integer, Byte, Name | a component on the object that implements `ICinematicPropertyTarget` |

## Time

Times are ticks at the sequence's tick rate (default 24000 per second). Ranges include the start tick and exclude the end tick.

## Cinematic Editor

**Window > AGES > Cinematics > Cinematic Editor** (also the **Open in Cinematic Editor** button on a sequence or a player). It follows what you select: a sequence, or an object with a Cinematic Player.

- **Add Track** adds a track of any type with a full-length section and the right channels; **Add Binding** adds a named object slot.
- Each track has a lane. Drag a section to move it, drag either end to resize it (both snap to display frames), double-click empty space to add a section, press Delete to remove the selected one. White diamonds are keys and events; slanted lines show the ease in and out.
- The selected section's fields show underneath. **Add keys at playhead** adds a key to every channel of the section, taking the value from the previous key.
- Drag the ruler to move the playhead. In Play mode this scrubs any player that uses the sequence.
- Every change can be undone. Problems show under the window with a **Fix** button (tick rate, empty range, section length, key order).

## Tests

Package tests run from the Test Runner (**Window > General > Test Runner**) once the package is listed under `testables` in the project manifest: edit-mode tests for cooking and the validator, and play-mode tests for fades, eased camera blends, events and restore.

## Not yet

A curve view with tangent handles, drag-and-drop of clips onto lanes, a Scene view overlay, animation layer masks and additive layers, light and material properties.
