# AGES Credits (`com.twest.ages.credits`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A licence and credits tracker for the assets in a game. Every imported asset gets a record (source, author, licence, link, date, licence text). A window lists the problems. A CREDITS file and an in-game credits list are written from the records.

## Quick start

1. Open Window > AGES > Credits > Licenses. Assets set up with AGES Asset Fetch already have a record. For other assets, select them in the Project window and use Assets > AGES > Credits > Record License.
2. Set the licence on each record. Fix every red and yellow row in the issue list at the bottom of the window.
3. Add GameObject > AGES > Credits > Credits Roll to a menu scene. It shows `credits-ingame.txt`, which is rewritten on every change.

Documentation: `Documentation~/index.md`.
