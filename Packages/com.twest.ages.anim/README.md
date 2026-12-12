# AGES Animation Core

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Skeletons, clips, pose sampling and layered batch playback, evaluated in a native library.

The `ages_anim` binary contains no Epic-derived code. It is normally used together with
`com.twest.ages.retarget` and `com.twest.ages.motion`, whose native binaries are covered by the
Unreal Engine EULA.

## Use

1. `Assets > Create > AGES > Animation Core > Skeleton`, drag the model onto **Source**, then **Cook**.
2. Create a **Clip** per `AnimationClip` the native side should play.
3. Add **AGES Animator** to the character and call `Play(clip, blendTime)`.

Windows are under `Window > AGES > Animation Core`. Components are under `Add Component > AGES > Animation Core`.
Sample scenes: `Window > AGES > Animation Core > Build Sample Scenes`. Native libraries are built with `scripts/build.sh all release --install`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
