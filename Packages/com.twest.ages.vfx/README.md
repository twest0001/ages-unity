# AGES VFX

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Particle effects: analytic emitters (every particle follows from the emitter's seed, its id and its age), simulated on the CPU or in a compute shader, drawn as sprites or meshes.

**Status:** native library built and tested (12 ctests, ASan/UBSan clean), bindings generated, compute and sprite/mesh shaders compile in Unity, validator passes (CPU burst, GPU match, editor audit, windows). Demo: `Assets/AgesVfxDemo` (batch entry point `Ages.Vfx.Demo.VfxDemoRun.Run`, `AGES_DEMO_ONLY=1` skips the gates).

To rebuild: `scripts/build.sh linux release --install`, then `python3 -I scripts/gen_bindings.py`.

Use: `Assets > Create > AGES > VFX > Effect`, then `GameObject > AGES > VFX > Effect` and assign it.

## Licences

See `NOTICE.md`. Users of this package owe Epic's royalties on their products when they pass the EULA's threshold (5% of gross revenue after the first US$1M per product), and a product with credits must include Epic's credit notice: "<Product> uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere." and "Unreal® Engine, Copyright 1998 – <year>, Epic Games, Inc. All rights reserved."
