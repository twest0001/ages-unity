# AGES Virtual Texturing

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Runtime virtual texturing for the Universal Render Pipeline (URP 17, RenderGraph only): a very large texture over a box
in the world, whose pages are rendered when the camera needs them and cached in a fixed atlas.

Licences: `NOTICE.md`. Design: `docs/systems/vt/DESIGN.md` in the repository.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). Uncompressed pages and one sampled volume only. Known gaps: `docs/STATUS.md`.

## Use

1. Create a virtual texture asset (*Create > AGES > Virtual Texturing*) and an empty GameObject with
   *AgesVirtualTextureVolume*. The box is centred on the object; its scale is the size in metres. The AGES Virtual Texturing renderer feature is added to the URP renderer on its own.
2. Put *AgesVirtualTextureWriter* on the renderers that paint into it, with a material using
   `AGES/Virtual Texture/Mesh Writer`.
3. Draw the surfaces that read it with `AGES/Virtual Texture/Lit`.
4. Optional: a quality asset (*Create > AGES > Virtual Texturing Quality*) on the renderer feature sets the per-frame budgets.
