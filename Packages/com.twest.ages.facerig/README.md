# AGES Face Rig

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties.

Face rig evaluation: control values in; joint deltas, blend shape weights and material-map weights out. Rigs come from binary `.dna` files (versions 2.1 to 2.8, imported as assets, with an optional skinned head built from the file's meshes) or are built in code with `FaceRigDescription`; the native library cooks both. Also: a 52-expression mapping for simple faces and runtime blending of heads of one family.

- Licences: the C# here is MIT; the `ages_facerig` native library is under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, `NOTICE.md`).
- Documentation: `Documentation~/index.md`.
Status: built and tested on Linux with the native tests and the Unity validator; the Windows library is cross-built (Windows status: `docs/STATUS.md`).
