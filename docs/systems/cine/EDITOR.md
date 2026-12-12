# Cinematics: editor tools

Rules: `docs/EDITOR-UX.md`. State: the debugger and the Cinematic Editor window are built and tested.

| Tool | Where | Done |
|---|---|---|
| Cinematic Sequence inspector | selecting a sequence | length summary, problems list, default fields |
| Cinematic Player inspector | selecting a player | Play, Pause, Stop in Play mode; missing sequence and bindings, with a fix that adds the binding entry |
| Cinematic Editor | Window > AGES > Cinematics, the hub, and a button on both inspectors | follows the selection; track names with mute and delete, one lane per track on a shared ruler, move and resize sections with frame snap, add sections, key and event ticks, selected section fields, add keys at playhead, scrub in Play mode, undo, issues with fixes |
| Cinematic Debugger | Window > AGES > Cinematics, and the hub | players in the open scenes, transport, problems |
| Create menu | GameObject > AGES > Cinematics | Cinematic Player |
| Curve view | below the lanes (toggle **Curves**) | channels of the selected section, one colour per channel; drag keys in time and value (frame snap, cannot pass neighbours); tangent handles on the selected cubic key (drag sets a user key, broken keys keep the other side); double-click a curve to add a key; Delete removes a key; wheel zooms (Shift: time only, Ctrl: value only); Frame; fields for tick, value, interpolation and tangent mode; undo |
| Drag and drop | lanes, and the area around them | animation clips, audio clips and cinematic sequences from the Project window: on a lane of the matching kind they become sections one after another from the drop time (overlaps go to the next row); anywhere else each kind makes a new track |
| Scene overlay | Scene view overlay menu > AGES Cinematics | shot at the playhead (highest-order camera cut), time and frame, scrub bar, step, Play, Pause, Stop for the player in Play mode; shares the playhead with the editor window |
| Validator | `-executeMethod Ages.Cine.Tests.CineValidator.Run` | cook and link, editor audit, open each window |

Scrub preview outside Play mode: the **Preview** toggle in the editor toolbar and the overlay starts a preview of the sequence on the Cinematic Player in the scene that uses it (the selected one first). Moving the playhead evaluates the sequence and writes the bound scene objects; events, finished callbacks and audio do not run. Turning it off, saving or closing the scene, entering Play mode, a script reload or editing another sequence restores every value. Editing the sequence while previewing re-cooks it on the next scrub.

The curve view draws weighted tangents as unweighted and cycling extrapolation as constant; the library plays them correctly.

Batch tests: `-executeMethod Ages.Cine.Tests.CineTestRunner.Run` (no `-quit`; the package must be under `testables`) runs the validator, every edit-mode test and every play-mode test, stepping nested coroutines and spacing frames 20 ms apart.
