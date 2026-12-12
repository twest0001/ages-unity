# AGES Ability

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Attributes, effects, abilities, tags and cues for Unity: a native library (`ages_ability`, hot-swappable in the editor) with this C# package on top. It is a fork of Unreal Engine's ability system, not made or endorsed by Epic Games.

## Quick start

1. **Create > AGES > Core > Tag Registry**, then **Create > AGES > Ability > Attribute Schema** (add `Health`).
2. **Create > AGES > Ability > Effect Definition** and add a modifier.
3. **Create > AGES > Ability > Ability Definition**, and put the effect under *Effects on activate*.
4. **GameObject > AGES > Ability > Ability World**, then **Ability Actor**. Give the actor the schema and the ability.
5. In code: `actor.TryActivate(ability)`.

Try effects without Play mode in **Window > AGES > Ability > Effect Simulator**. Watch live actors in **Ability Debugger**. **Tools > AGES > Ability > Validate All** cooks and links every asset.

Import the **Ability arena sample** from the Hub (or Package Manager > Samples) and run **Tools > AGES > Ability > Create Sample Scene**; it authors the assets and the scene under the AGES generated-files folder. It shows a scripted fight, a 10 000 actor crowd and a hot swap in the middle of it.

## Parts

| Part | What it does |
|---|---|
| `Runtime/` | Assets and cooking, the formula language, `AbilityWorld`, `AbilityActor`, behaviours and waits, cues, animation events |
| `Runtime/EpicDerived/` | Effect and ability definitions and their cookers (Unreal Engine EULA) |
| `Editor/` | Inspectors, formula editor, effect simulator, debugger, tag manager, importers, validator |
| `Documentation~/` | [Overview](Documentation~/ability.md), [formulas](Documentation~/formulas.md), [tools](Documentation~/tools.md) |

Networking is in the separate adapter package `com.twest.ages.ability.netcode`.

## Licence

Own code: MIT (`LICENSE.md`). `Runtime/EpicDerived/` and the native binaries: Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`). See the repository's `NOTICE.md`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
