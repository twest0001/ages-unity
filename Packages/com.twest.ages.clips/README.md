# AGES Clips (`com.twest.ages.clips`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Clip and replay capture for any game: a ring buffer keeps the last 30 seconds at a cost far under 1 ms per frame, one key saves them as an MP4 clip (horizontal, and a vertical 9:16 crop that follows your subject) with an optional caption, and a replay camera (free camera or follow an object) works with AGES Replay when it is installed. Docs: `Documentation~/index.md`.

## Quick start

1. Choose GameObject > AGES > Clips > Clip Recorder, and assign the player as **Subject**.
2. Press Play. **F9** saves a clip; **Shift+F9** asks for a caption first. Clips go to your Videos folder, in AGES Clips.
3. Install ffmpeg (or set its path on the recorder) to get MP4; without it the clip is saved as an .avi. The game's sound is kept too and muxed into the MP4.
