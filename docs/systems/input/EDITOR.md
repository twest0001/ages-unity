# Input mapping: editor UI (EDITOR-UX section 14)

Copyright (c) Tanner West. SPDX-License-Identifier: MIT.

## Who and what for
A gameplay programmer or designer who defines actions, binds keys to them and finds out why an action did or did not fire.

## Written
| Surface | File | Contents |
|---|---|---|
| Action and context inspectors | `Editor/InputAssetEditors.cs` | `AgesInspector` with live issues |
| Modifier and trigger elements | `Editor/InputSettingsDrawers.cs` | type picker, then the type's fields |
| Mapping element | same | action, key with a pick menu, mappable name, chains |
| Input Debugger (`Window/AGES/Input Mapping`) | `Editor/InputDebuggerWindow.cs` | per player: mappings in evaluation order, action values |
| Menus | `Editor/InputAssetEditors.cs` | `Tools/AGES/Input Mapping/Validate All`, `GameObject/AGES/Input Mapping/Input Player` |

## Still to do
- Search in the key menu (the menu and a **Listen** button exist).
- Conflict issues on mappings with fixes, and cook status in the header.
- Dead-zone and response-curve plots (`PlotView`); trigger timing on `TimelineStrip`.
- Debugger: player picker, context stack, event timeline, key state, native log; replace the single text label with lists.
- Run `scripts/gen_editor_icons.py` (rows are added), wire the icons, and take screenshots in `docs/editor-shots/input-*.png`.
- Undo check for every inspector action (`editor.undo`).
