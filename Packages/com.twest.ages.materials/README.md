# AGES Materials

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Layered materials, layer blends and material instances for URP. Design: `docs/systems/materials/DESIGN.md`.

**State: built and run.** Native tests 4 of 4 (also under ASan and UBSan), a debug-to-release hot swap of the
library (`swaptest materials`) and the unloadable check pass; the Linux and Windows libraries are installed
in `Plugins/`. The last Unity batch run passed the validator (struct layouts, library load, four example
materials compiled to shaders). The demo image checks (`Assets/AgesMaterialsDemo`: shader swap, two
instances differ, an override animates, not black) passed when the system was first built and were not rerun for this release. The Windows library is built with MinGW but never loaded on
Windows. No EditMode or PlayMode test assembly. Gaps: no energy compensation or rough refraction, subsurface is
a wrap term, reflections do not blend probes, each instance compiles its own shader, no isolate or mask views in
the Layer Stack window.

1. `Tools/AGES/Materials/Create Example Materials`, or Create → AGES → Materials.
2. Press **Compile shader** in each layered material's inspector.
3. Put an **AGES Material Binder** on a renderer and give it the material.

`Window/AGES/Materials/Layer Stack` shows what a stack costs and copies its HLSL.
