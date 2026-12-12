# AGES UI Flow

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Screen stacks and queues, back handling, input routing between game and UI, hold actions, input-method detection and
button prompts, on top of UI Toolkit. Design: `docs/systems/uiflow/DESIGN.md`.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built and not run. Known gaps: `docs/STATUS.md`.

## Licence

| What | Licence |
|---|---|
| C# binding in this package (outside any `EpicDerived/` folder) | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| The native library `ages_uiflow`, which contains code from `epic/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

**Royalties** (EULA sections 21 and 22): a product built with these packages is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project (in `UserSettings/`). Until it is accepted, player
builds are refused (`AgesLicenseGate.blockBuildsUntilAccepted`, default on; off means a notice only).

## Use

1. `GameObject > AGES > UI Flow > Player` creates an object with a `UIDocument` and an **AGES UI Flow Player**. Give the `UIDocument` a Panel Settings asset.
2. Create the assets from `Assets > Create > AGES > UI Flow`: an **Action Set** (actions, keys, hold times, which one is Back), a **Glyph Set** (button prompts per input type), a **Layer Setup** and a **Screen** per screen. Assign them on the player.
3. Show a screen from code: `player.Push(layerName, screenAsset)` (the layers come from the Layer Setup); `player.Back(screen)` goes back from a screen. Screens on higher layers take input first; the action bar and `player.InputType` follow the device in use.
4. Add `AGES/UI Flow/Action Binding` and `Visible For Input` components to UI Toolkit elements to bind them to actions and show them for one input type only.

`Window > AGES > UI Flow > Debugger` shows the live stacks and input mode; `Window > AGES > UI Flow > Action Catalog` lists the actions; `Tools > AGES > UI Flow > Validate All` checks the assets. The **Menu Flow** sample (Package Manager > Samples) builds a HUD, a pause menu and a hold-to-confirm modal in code.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
