# AGES Input Mapping

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Actions, prioritised mapping contexts, modifiers, triggers, chords, input modes and key remapping on top of the
Unity Input System. **Status:** built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built and not run. Known gaps: `docs/STATUS.md`.

## Use

The project's **Active Input Handling** (Player settings) must be **Input System Package** or **Both**; with the old Input Manager alone no device input arrives.

1. `Assets > Create > AGES > Input Mapping > Action` for each thing a player can do.
2. `Assets > Create > AGES > Input Mapping > Mapping Context`: bind keys to actions, with optional modifiers and triggers.
3. `GameObject > AGES > Input Mapping > Input Player`, add contexts with priorities, then react through its events,
   `ActionEvent`, or `ReadValue<T>(action)`.

`Window > AGES > Input Mapping > Input Debugger` shows resolved mappings and values in Play mode.

## Licence

| What | Licence |
|---|---|
| C# in this package | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| Native library (`ages_input`), which contains code from `native/systems/input/epic/` | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here); see `NOTICE.md` at the repo root |

**Royalties** (EULA sections 21 and 22): a product built with this package is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."
