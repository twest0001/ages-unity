# Ephem: editor layout

House style: `docs/EDITOR-UX.md`. Code: `Packages/com.twest.ages.ephem/Editor/`. Checked in Unity from batch captures.

| Surface | Content | File |
|---|---|---|
| `Window/AGES/Day Cycle` | world field, city preset, timeline with sunrise / noon / sunset pins, readout, sun and moon elevation plot, profile inspector, issue list | `DayCycleWindow.cs` |
| `Window/AGES/Day Cycle Debugger` | clock and Julian dates, sidereal times, body table, modifier weights | `DayCycleDebuggerWindow.cs` |
| Inspectors | world, profile, modifier, binding, sky dome, star catalogue (`AgesInspector`) | `EphemInspectors.cs` |
| `GameObject/AGES/Day Cycle` | world with sun and moon lights | `EphemMenus.cs` |
| Scene view | sun and moon paths, north arrow, modifier volumes; time slider overlay | `EphemSceneTools.cs` |
| Batch validator | `Ages.Ephem.Editor.AgesEphemValidation.Run` | `AgesEphemValidation.cs` |

`DstRuleDrawer.cs` shows each daylight saving rule as a sentence.
