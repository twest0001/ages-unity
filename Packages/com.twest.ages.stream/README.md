# AGES World Streaming

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

## Licence

| What | Licence |
|---|---|
| C# binding in this package | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| The `ages_stream` native library, which contains code from `epic/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

Royalties and credits are as for the other AGES system packages; `Window/AGES/About` shows them.

## Runtime

- `StreamingWorld` (component, in the persistent scene): owns one world for a cooked `StreamingLayout`. In Play Mode it
  creates itself and ticks after `LateUpdate`; `Create()` and `Tick(dt)` drive it by hand (Edit Mode too).
- `StreamingSource` (component): on cameras and players. With none enabled, `Camera.main` is used.
- Cells are additive scenes (default) or Addressables scenes. Each has one root, `__CellRoot`, saved inactive:
  Loaded = scene in, root inactive; Activated = root active. Players need the cell scenes in Build Settings.
- Activations and proxy shows run within `executionBudgetMs` per frame; blocking ones do not wait.
- Layers: `SetLayerState` / `GetLayerState`; takes effect at the next tick.
- Preloading (teleports): `await world.WaitUntilLoaded(position, radius)`, or `RequestArea` and poll `IsReady`.
- Events: `CellActivated`, `CellUnloaded`, `OnBlockingChanged`.

## Limits

- A custom `ICellLoader` is not carried across a script reload.
- Addressables handles are lost on a script reload; such cells are then unloaded by scene.
- The Addressables loader (`AGES_STREAM_ADDRESSABLES`, on when the Addressables package is installed) has only been
  compile-checked against stubs: this project does not install Addressables, so it has not run yet.
- A cell with an empty scene path (or address) counts as loaded at once: its content is in the persistent scene.

## Tests

`Tests/Runtime` (Play Mode) and `Tests/Runtime/EditMode`. The cell scenes under `Tests/Runtime/TestCells` are written by
`-executeMethod Ages.Stream.Tests.TestCellBuilder.Build`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
