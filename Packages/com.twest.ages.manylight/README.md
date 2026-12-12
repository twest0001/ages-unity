# AGES Many Lights (`com.twest.ages.manylight`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Hundreds of shadowed point, spot and rectangle lights in URP (Deferred or Deferred+ renderer), by stochastic sampling with a temporal resolve.

Status: built and tested on Linux. Screen-space shadows only: the hardware ray path compiles but has never run, so off-screen and hidden geometry casts no shadow. Known gaps: `docs/STATUS.md`.

## Use

1. Create lights with **GameObject > AGES > Many Lights**, or convert the open scenes' lights with **Tools > AGES > Many Lights > Convert Unity Lights** (one Undo step, with a progress bar; the Debugger offers the same as a fix). **Convert Unity Lights In All Scenes** does every scene under Assets, keeps a copy of each changed scene, and **Undo Convert In All Scenes** restores them. The **AGES Many Lights** renderer feature is added to the URP renderer on its own.
2. **Window > AGES > Many Lights > Debugger** shows setup problems and the debug views.

Manual: `docs/systems/manylight/MANUAL.md` in the repository. Licences: `NOTICE.md`.
