# AGES Storm Director

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A timeline of weather phases (calm or preparation, build-up, landfall peak, eye, back wall, aftermath) that drives the AGES
sky and volumetric clouds, wind, rain, hail and ice, lightning and flood water over time, with a seeded gust schedule,
countdown events other systems can listen to, storm type presets and live preview scrubbing in the editor.

Part of the AGES tools for any game that has weather. Full guide: `Documentation~/index.md`.

## Quick start

1. `GameObject > AGES > Storm Director > Thunderstorm` (or Hub > Storm Director > Set up). It adds a **Storm Director**, a saved
   **Storm Timeline** and the drivers that fit your scene.
2. Open `Window > AGES > Storm Director > Storm Director`, drag the timeline to scrub the storm, press **Play** to watch it.
3. Press Play in the editor: the storm runs from the start (turn off *Play on start* to start it from code with `Play()`).
