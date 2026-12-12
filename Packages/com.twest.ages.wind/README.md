# AGES Wind

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Wind sources and force volumes, bone wind for instanced skinned foliage (simulated on the CPU by the `ages_wind`
native library) and a procedural foliage ecosystem simulation.

Status: built and tested on Linux with the native tests and the Unity validator; the Windows library is cross-built (Windows status: `docs/STATUS.md`). See `docs/STATUS.md` for known gaps.

## Use

1. Add a **Wind World** (`GameObject > AGES > Wind > Wind World`). Its forward axis is the wind direction.
2. Create a **Wind Species** (`Assets > Create > AGES > Wind > Wind Species`) and give it a skinned mesh prefab (or a
   static grass mesh). It cooks itself when it or its mesh is saved or imported (*Cook On Import*); **Cook** forces it.
3. Add a **Wind Foliage Renderer** with the species, a material using `AGES/Wind/Foliage Lit` and some instances.
4. Add **Wind Source**, **Wind Force**, **Wind Capsule** or **Wind Velocity Volume** components as needed.

Licences: `NOTICE.md`. Design: `docs/systems/wind/DESIGN.md` in the repository.
