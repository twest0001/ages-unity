# AGES Cloth

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Skinned-mesh cloth for Unity: springs and XPBD, bending, tethers, max distance and backstop, aerodynamics and wind,
collision with bone shapes and PhysX colliders, self-collision, sim LODs and a hot-swappable native library.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). The sample must be imported from the Package Manager (or the Hub's Samples button); then run **Tools > AGES > Cloth > Create Sample Scene**. Known gaps: `docs/STATUS.md`.

## Licence

| What | Licence |
|---|---|
| C# outside `Runtime/EpicDerived`, icons and documentation | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| `Runtime/EpicDerived/` (cloth settings and the generated config binding) | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |
| Native system library `ages_cloth`, which contains code from `epic/` folders | Unreal Engine EULA only |

**Royalties** (EULA sections 21 and 22): a product built with these packages is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project.

See `Documentation~/index.md` for use.
