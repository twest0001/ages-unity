# AGES Camera

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties (`LICENSE-UnrealEngine-EULA.md`). The C# in this package is MIT; the `ages_camera` native library contains code derived from Unreal Engine.

Design: `docs/systems/camera/DESIGN.md`. Manual: `Documentation~/index.md`.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built and not run. The editor windows are text only. Known gaps: `docs/STATUS.md`.

## Known limits

- **Play mode with domain reload disabled.** Entering play mode with "Reload Domain" turned off is not supported. In an early demo run with it off, the camera stopped updating (the per-frame step never ran, so poses stayed empty) and starting a shake from a brain threw a null reference in `AgesCameraSet.Cook`. The cause was not isolated. The likely suspects are the static state in `AgesCameraWorld` (the hook flag, cached sets, views and buffers survive play-mode exits while Unity resets the player loop and runs the quit handler) and Unity's static cleanup. Keep "Reload Domain" on for camera work; the demo scene and the tests use normal play-mode entry.
- The Windows library is cross-built and checked for imports, not run.
