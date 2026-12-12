# AGES Deform

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

GPU mesh deformer graphs. Design: `docs/systems/deform/DESIGN.md`.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). The generated bindings are committed; after a change to a public header run `python3 -I scripts/gen_bindings.py`. No editor windows yet. Known gaps: `docs/STATUS.md`.

1. Create a graph: *Assets > Create > AGES > Deform > Graph*, and fill in nodes and links, or start from *Linear Blend Skinning Graph* in the same menu.
2. It cooks itself when saved or imported (the graph's *Cook On Import* switch), writing the compute shaders and a program asset under `Generated/`. *Assets > AGES > Deform > Cook Graph* cooks by hand.
3. Add *AGES/Mesh Deformer* to a `SkinnedMeshRenderer` or `MeshFilter` object and assign the program.

See `NOTICE.md` for what is under which licence.
