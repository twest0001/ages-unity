# AGES Core

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

## Licence

| What | Licence |
|---|---|
| C# binding in this package (outside any `EpicDerived/` folder) | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| The `ages_tags` native library, which contains code from `epic/` folders (the `ages_loader` library is AGES's own code, MIT) | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

**Royalties** (EULA sections 21 and 22): a product built with these packages is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project (in `UserSettings/`). Until it is accepted, player
builds are refused (`AgesLicenseGate.blockBuildsUntilAccepted`, default on; off means a notice only).

## What is in it

- **Loader binding.** The only `DllImport` in the repo is to `ages_loader`.
- **Host conventions** declared to the libraries: up (0,1,0), forward (0,0,1), right (1,0,0), left-handed, metres.
- **`SystemHandle<TApi>`**: attach or open a system, its function table in a `SharedStatic` for Burst jobs, job dependency, state save.
- **Hot-swap** (editor only): a poll of `native/out/<preset>/`, `Tools/AGES/Swap Now`, `HotSwap.Request(name)`,
  `Window/AGES/Core/Swap History` with revert, and `IHotSwapParticipant` for re-registering host assets.
- **Generated bindings** in `Runtime/Generated/` (`scripts/gen_bindings.py`), checked by `Tools/AGES/Check Binding Layout`.

## Burst

A `[BurstCompile]` job calls a library through a `delegate* unmanaged[Cdecl]` field held in a `SharedStatic`
(`FunctionPointer<T>(IntPtr)` also works). Burst passes 8-byte handle structs by value but rejects larger structs
(error BC1064), so RANGE entry points take views by pointer.

## Where the libraries are loaded from

| | Loader | System libraries |
|---|---|---|
| Editor | `Plugins/<OS>/x86_64/` of this package | `native/out/<preset>/` when present, else the system package's `Plugins/<OS>/x86_64/`, always from a shadow copy in `Library/AgesStaging/` |
| Linux player | `<Game>_Data/Plugins/x86_64/` | `<Game>_Data/Plugins/x86_64/`, loaded in place |
| Windows player | `<Game>_Data/Plugins/x86_64/` | `<Game>_Data/Plugins/x86_64/`, loaded in place (Windows status: `docs/STATUS.md`) |

Hot-swap is compiled out of players. Rebuild and install the binaries with `scripts/build.sh all release --install`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
