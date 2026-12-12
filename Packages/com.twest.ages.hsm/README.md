# AGES State Machines

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

## Licence

| What | Licence |
|---|---|
| C# binding in this package (outside any `EpicDerived/` folder) | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| Native system library (`ages_hsm`), which contains code from `epic/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

**Royalties** (EULA sections 21 and 22): a product built with these packages is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project (in `UserSettings/`). Until it is accepted, player
builds are refused (`AgesLicenseGate.blockBuildsUntilAccepted`, default on; off means a notice only).

## Use

- `StateMachineAsset` (asset): states in a list, each naming its parent; tasks, transitions and conditions.
- `StateMachineHost` + `StateMachineRunner` (components), or `HsmScheduler` for agents that are plain data.
- Task kinds are matched by name to `IStateTask` implementations (`HsmScheduler.RegisterTask`), called on the main thread.
- `tick_range` runs from a Burst job over batches of instances; commands are dispatched afterwards in instance order.
- `Window/AGES/State Machines/State Machine Debugger` (also on the AGES hub) shows the active path of the selected runners, or of every running instance, with search, instance counts and the hsm log.
- `GameObject/AGES/State Machines/State Machine Host` creates a host; `Assets/Create/AGES/State Machines/State Machine` creates an asset; the components are under `Component/AGES/State Machines/`.
- The `State Machine` inspector edits the tree as a tree, with pickers for parameters and targets. Renaming a state updates
  its children and the transitions that target it; edits are undoable. In Play Mode it shows how many instances are in each
  state and can push the edited asset to them (they restart from the root).
- The `State Machine Runner` inspector shows the live path, edits parameters and sends events.
- A task result carries the activation number of the entry it answers; `HsmScheduler` does this for you.

After a script reload the instances live on in the library, but a scheduler's running tasks are managed state and are not rebuilt.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
