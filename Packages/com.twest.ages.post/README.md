# AGES Post

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Post-processing extras for URP: histogram auto exposure, local exposure, lens flares, gather depth of
field (ported gather kernels, scattered bokeh sprites, swirl, barrel and squeeze shaping) and convolution bloom (GPU FFT, with a default kernel image included) work. What each effect does is in
`Documentation~/index.md`; design in `docs/systems/post/DESIGN.md`.

**State: built and run.** Native tests 12 of 12 (also under ASan and UBSan), header checks pass, the Linux and
Windows libraries are installed in `Plugins/`. The last Unity batch run passed both validators, all 9 compute kernels
and the flare shader, and the demo image checks (`Assets/AgesPostDemo`: exposure lifts the dark room, local
exposure changes the image, flares add light). Lens flares are gentle by default (threshold 8, scaled
intensity). Depth of field and bloom have GPU checks on synthetic images (also as EditMode tests in `Tests/Editor`). Not checked: GPU against the CPU reference, XR.

Use: **GameObject > AGES > Post > Post Volume** (it adds the renderer feature too; **Tools > AGES > Post > Add Renderer Feature** does only that);
**Tools > AGES > Post > Run Validators** checks the setup.

## Licence

See `NOTICE.md` and `LICENSE-UnrealEngine-EULA.md`. A game that uses the Unreal-derived parts is a Product under the EULA: 5% royalty to Epic on gross revenue past the first $1M lifetime, and Epic's credit lines in games that have credits.
