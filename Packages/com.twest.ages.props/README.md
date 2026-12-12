# AGES Prop Tagger (`com.twest.ages.props`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Tag props with physics weight (from size and material presets), wind-liftable behaviour that follows AGES Wind, breakable behaviour (AGES Destruction, or joints that snap under force), and funny display names. A window tags a whole selection or folder of prefabs with sensible guesses. Docs: `Documentation~/index.md`.

## Quick start

1. Select props in the scene or Project window and open Window > AGES > Prop Tagger > Prop Tagger.
2. Press Use selection (or choose a folder and press Plan folder) and check the guessed material, flags and names.
3. Press Apply tags: one Undo step for scene objects, saved prefabs for assets.
