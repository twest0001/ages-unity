# Cinematics: editor tools

Rules: `docs/EDITOR-UX.md`. State: the debugger window is built and tested; the editor window below is not built.

| Tool | Where | Done |
|---|---|---|
| Cinematic Sequence inspector | selecting a sequence | length summary, problems list, default fields |
| Cinematic Player inspector | selecting a player | Play, Pause, Stop in Play mode; missing sequence and bindings, with a fix that adds the binding entry |
| Cinematic Debugger | Window > AGES > Cinematics, and the hub | players in the open scenes, transport, problems |
| Create menu | GameObject > AGES > Cinematics | Cinematic Player |
| Validator | `-executeMethod Ages.Cine.Tests.CineValidator.Run` | cook and link, editor audit, open each window |

Not built: the Cinematic Editor window (track tree, lanes, `TimelineStrip`, curve view, add key, drag and drop, scrub preview that restores), the Scene overlay, icons for the two authoring types, window captures.
