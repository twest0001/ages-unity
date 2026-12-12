# AGES Retargeting and IK

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Rigs, retargeters, full-body IK and offline bake to AnimationClip.

## Use

1. Create a **Rig** per skeleton (`Create From Humanoid Avatar`, or add chains and goals by hand).
2. Create a **Retargeter**, open it in `Window > AGES > Retargeting and IK > Retarget`, then **Map Chains**,
   **Auto-Align Pose** and **Default Ops**.
3. Retarget live with *AGES Retarget Runtime*, or bake `.anim` / AGES clips from the window.

*AGES IK* solves a rig's goals on top of any character: `SetGoal(name, position, rotation)`.

Native libraries are built with `scripts/build.sh all release --install`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
