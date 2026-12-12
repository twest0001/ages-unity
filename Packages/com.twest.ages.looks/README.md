# AGES Storm Looks

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Lighting, sky, fog and post-processing looks for each phase of a storm, blended by the storm director, and a
"lights come back on" helper that switches house lights back on street by street in a wave.

Needs the AGES Storm Director (`com.twest.ages.storm`) and the AGES Sky. Full guide: `Documentation~/index.md`.

## Quick start

1. `GameObject > AGES > Storm Looks > Storm looks` (or Hub > Storm Looks > Set up). It adds a **Look Blender** with a default
   look for each phase and a **Lights Restore**.
2. Open `Window > AGES > Storm Looks > Storm Looks` to preview a look, edit it or swap it.
3. Mark your house lights: `GameObject > AGES > Storm Looks > Mark lights as house lights`.
