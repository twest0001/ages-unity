# AGES Playtest Kit (`com.twest.ages.playtest`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A playtest kit for any game: run 2 to 4 local copies for co-op testing, an fps, frame time and memory display, a one-key bug report (screenshot, log tail, scene, position, settings and the last clip), an in-game feedback button and an end-of-session 3 question survey, uploads to a Discord webhook or a small self-hosted receiver, opt-in telemetry written as JSON, and a build script that makes Windows and Linux playtest builds with a build id for Steam Playtest or a zip link. Docs: `Documentation~/index.md`.

## Quick start

1. Choose GameObject > AGES > Playtest Kit > Playtest Kit, then open Window > AGES > Playtest Kit > Playtest Kit.
2. Press Play: **F3** fps display, **F8** bug report, **F7** feedback.
3. To send reports from friends' builds, paste a Discord webhook in the window's **Where reports go** section and press **Build playtest builds**. The address is saved outside the project and only written into the builds.
