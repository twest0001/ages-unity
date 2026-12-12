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

Not built: scrub preview outside Play mode (the playhead and shot update, the scene objects do not). The curve view draws weighted tangents as unweighted and cycling extrapolation as constant; the library plays them correctly.
