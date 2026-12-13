# AGES IK

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties (`LICENSE-UnrealEngine-EULA.md`). The C# in this package is MIT; the `ages_ik` native library contains code derived from Unreal Engine.

Character IK for humanoids, solved in a native library for many characters at once: two-bone limbs with pole targets, stretch and soft IK, hands that grip a moving handle with curled fingers, foot placement on uneven ground, a light full-body reach solver and look-at.

Design: `docs/systems/ik/DESIGN.md`. Editor: `docs/systems/ik/EDITOR.md`. Manual: `Documentation~/index.md`.

Status: built and tested on Linux (native tests and the Unity edit-mode tests); the Windows library is cross-built and not run. Known gaps: `docs/STATUS.md`.

## Known limits

- The thumb is the weakest part of the wrap: it lands within about 3.5 cm of the surface, the four fingers within about 0.3 cm.
- The full-body solver is a compact position-based solver over the bones of the IK rig. The asset-driven Unreal PBIK (goals, bone settings, assets) stays in `com.twest.ages.retarget`.
- A character must appear once per frame in a batch; the library does not solve the same character twice in one call.
- The Windows library is cross-built and checked for imports, not run.
