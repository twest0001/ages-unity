# AGES Rig Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A rigging graph virtual machine: node graphs that read and write bones, nulls, controls and curves,
evaluated natively in jobs.

**Status:** built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). There is no graph editor yet. Known gaps: `docs/STATUS.md`.

## Use

1. Create a hierarchy: `Assets > Create > AGES > Rig Graph > Rig Hierarchy`, then
   *Import From Selected Skeleton* in its inspector.
2. Create a program: `Assets > Create > AGES > Rig Graph > Rig Program`. Until the graph editor exists,
   fill it from code with `RigGraphBuilder`.
3. Add *AGES Rig Graph* to the character and assign both.

Native libraries are built with `scripts/build.sh all release --install`.

## Licence

See `NOTICE.md`.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."
