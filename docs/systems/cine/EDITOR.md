# Cinematics: editor tools

Rules: `docs/EDITOR-UX.md`. State: the debugger and the Cinematic Editor window are built and tested.

| Tool | Where | Done |
|---|---|---|
| Cinematic Sequence inspector | selecting a sequence | length summary, problems list, default fields |
| Cinematic Player inspector | selecting a player | Play, Pause, Stop in Play mode; missing sequence and bindings, with a fix that adds the binding entry |
| Cinematic Editor | Window > AGES > Cinematics, the hub, and a button on both inspectors | follows the selection; track names with mute and delete, one lane per track on a shared ruler, move and resize sections with frame snap, add sections, key and event ticks, selected section fields, add keys at playhead, scrub in Play mode, undo, issues with fixes |
| Cinematic Debugger | Window > AGES > Cinematics, and the hub | players in the open scenes, transport, problems |
| Create menu | GameObject > AGES > Cinematics | Cinematic Player |
| Validator | `-executeMethod Ages.Cine.Tests.CineValidator.Run` | cook and link, editor audit, open each window |

Not built: a curve view with tangent handles, drag and drop of clips onto lanes, the Scene overlay, scrub preview outside Play mode.
