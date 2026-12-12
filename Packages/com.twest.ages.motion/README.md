# AGES Motion

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Inertialization, motion matching, motion warping and pose warping.

## Use

- **Inertialization**: add *AGES Inertialization* beside a Mecanim Animator or an AGES character, set
  transitions to duration 0 and call `Request(duration)`, or put *Inertialize On Enter* on a state.
- **Motion matching**: create a *Motion Schema* (`Add Locomotion Channels`) and a *Motion Database*,
  build it in `Window > AGES > Animation > Motion Database`, add *Motion Matcher* and call
  `SetInput(velocity, facing)` each frame. The *Motion Matching Debugger* shows what was chosen and why.
  With root motion on, the clips move the character and the search sees a velocity that follows your
  input; with *Root Motion* set to None you move it yourself and the search uses its measured velocity.
- **Motion warping**: add a *Warp* window to an AGES clip, add *Motion Warping* and call
  `SetTarget(windowName, transform)`.
- **Pose warping**: add *Pose Warping* for orientation and stride warping. Stride warping needs IK foot
  bones and a leg IK solve after it.

Native libraries are built with `scripts/build.sh all release --install`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
