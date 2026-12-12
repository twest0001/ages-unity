# AGES Credits

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Tracks where every imported asset came from and what its licence asks of your game, and writes the credits for you.

## What a record holds

| Field | Meaning |
|---|---|
| Name, source, author, links | Who made it and where it is. |
| Licence | One id from the list (CC0, CC-BY, CC-BY-NC, Unity Asset Store, Fab, Own, Custom, Unknown ...). The id decides what the checks say. |
| Licence text | A snapshot saved when the record is made, so it survives the source page changing. You can paste the real text, or point **Screenshot or file** at a screenshot of the licence page in the project. |
| Files | The folders and files the record covers. |
| In the credits | Untick for assets only used while building the game. |
| Credit line | Leave empty for the generated line, or write your own. |

Records live in `Assets/AGES/Credits/licences.json`, one file that diffs and merges well.

## The Licences window

Window > AGES > Credits > Licences (F1 opens this page). The list on the left has a coloured chip per record: green (fine), yellow (needs a credit, forbids changes, or must be shared alike) and red (unknown, or not allowed in a paid game). The issue list at the bottom says what is wrong and has a button for the fix where there is one.

| Problem | Level | Fix button |
|---|---|---|
| Unknown licence | Error | Set the licence on the record. |
| Non-commercial licence in a commercial game | Error (warning when the game is not commercial) | Replace the asset. |
| Credit needed but no author recorded | Error | Type the author. |
| No-derivatives licence (setup converts and re-materials assets) | Warning | Ask the author or replace the asset. |
| Share-alike licence | Warning | Read what it asks of your game. |
| Custom licence | Warning | Paste its text into the record. |
| No licence text or screenshot saved | Warning | **Save licence text**. |
| CREDITS.md out of date while a credit is needed | Warning | **Update credits**. |
| Folder in a checked folder with no record | Warning | **Add record**. |
| Record whose files are gone | Info | **Remove record**. |

**Project settings** (collapsed at the bottom of the right pane): game name, "Commercial game" (default on), "Fail build on licence errors" (default off), write `CREDITS.md` next to Assets, the folders to check for unrecorded assets (default `Assets/AGES/Asset Library`), and extra credit lines.

## Generated files

* `Assets/AGES/Credits/CREDITS.md` and, when enabled, `CREDITS.md` next to Assets: assets that need a credit first, then the others. The same records always give the same text.
* `Assets/AGES/Credits/credits-ingame.txt`: plain text for a credits screen.

Both are rewritten on every change and before every build. The **Credits Roll** component (GameObject > AGES > Credits > Credits Roll) scrolls the text on screen; read its `Text` property to show it in your own UI.

If any asset came from Poly Haven the generated credits also say "Powered by Poly Haven", which its API terms ask for.

## Batch

```
Unity -batchmode -projectPath <project> -executeMethod Ages.Credits.EditorTools.CreditsBatch.Check
```

prints every problem and `AGES-PASS credits.licences` or `AGES-FAIL`, and exits 1 when there are errors. `CreditsBatch.Regenerate` rewrites the credits files.

## What this tool is not

It records and checks. It does not give legal advice: a licence id is only as good as the record. When in doubt read the licence on the source page.
