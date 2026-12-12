# AGES Clips

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Save the last seconds of your game as a clip with one key, for sharing and for bug reports. Nothing in it is specific to one game.

## Quick start

1. **GameObject > AGES > Clips > Clip Recorder** (or **Window > AGES > Hub > Set up** for Clips).
2. Assign **Subject** (the player or the vehicle the vertical crop should keep in frame).
3. Press Play. **F9** saves the buffered seconds; **Shift+F9** opens a caption box first (Enter saves, Esc cancels). A short message shows the file name.

Saved files, in `Videos/AGES Clips/<game>/` (or the folder in the settings, or `AGES_CLIPS_DIR`):

| File | What |
|---|---|
| `<game>_<time>[_caption]_h.mp4` | the whole picture |
| `<game>_<time>[_caption]_v.mp4` | a 9:16 crop that follows the subject (1080 x 1920 sized for phones when the capture height is 1920, otherwise 9:16 of the capture height) |
| `....json` | caption, files, length |
| `....txt` | the caption, only when it could not be drawn into the picture |

## How it stays cheap

The main thread does three small things per captured frame: copy the screen into a small texture, blit it down to the capture size, and ask the GPU to read it back a few frames later (`AsyncGPUReadback` into a native buffer that a worker thread reads directly). Two background threads compress each frame to JPEG (a small baseline encoder that ships in the package) and add it to a ring buffer of compressed frames. The recorder shows its measured main-thread cost per captured frame in the Clips window and the inspector; the target is below 1 ms. With 720p at 24 fps, 30 seconds use about 20 to 40 MiB. The buffer is limited by seconds **and** by memory (`maxMemoryMiB`), whichever comes first. If the workers fall behind, frames are dropped (counted in the window) instead of stalling the game.

The first frames are compared with a reference screenshot once, to find out whether the platform's readback is upside down; the recorder corrects this by itself.

## Vertical 9:16 with the subject in frame

When **Record vertical** is on, every frame also stores a 9:16 crop (full height) taken around the subject's screen position. The crop center follows the subject with a critically damped movement (**Crop follow seconds**) and is never allowed to leave the subject nearer than 15% of the crop width to the edge. With no subject the crop stays in the middle. The crop is made while recording, so saving is instant. If the screen is narrower than 9:16 no crop is stored.

## MP4, ffmpeg and captions

Clips are written as MJPEG `.avi` first (fast, no encoding), then converted to H.264 MP4 with **ffmpeg** when it can be found: the path in the settings, `AGES_FFMPEG`, next to the game (`ffmpeg`, `ffmpeg/`, `tools/`), then the PATH. ffmpeg is not shipped with AGES (its licence differs by build); get it from ffmpeg.org. Without ffmpeg the `.avi` stays (plays in VLC and most editors, but not in browsers or Discord previews). Captions are drawn into the picture by ffmpeg (white text, black outline, wrapped to the width); if that ffmpeg has no text filter the caption goes into a `.txt` beside the clip. 

## Sound

The recorder keeps the last seconds of the game's mixed sound (everything the AudioListener hears, as 16-bit stereo at the output rate, about 12 MiB for 30 seconds) next to the frames and puts the matching part into the MP4 as AAC (setting *Audio kbps*). It works through a small hidden component added to the AudioListener's object, so it follows the listener when the listener changes. The cost is a short copy on the audio thread. Without ffmpeg the sound is saved as a `.wav` beside the `.avi`. Turn it off with *Record audio*. The sound is lined up with the pictures by time and can be off by the audio output latency (a few hundredths of a second). Sounds that bypass the listener (the Unity video player, middleware that writes straight to the device) are not captured.

## Checking a build

Start a built game with `-ages-clips-bench`. It measures the frame time with the recorder off and on, plays a tone, saves a clip, checks that the file has a sound track and quits with exit code 0 or 1. The lines start with `AGES-INFO clips.bench`, `AGES-PASS clips.bench` or `AGES-FAIL clips.bench`. Measured in a Linux player (1280x720, Vulkan, a scene running at over 1000 fps, so the numbers are the worst case for relative cost): the recorder added 0.05 to 0.09 ms per frame, the encoder threads need about 30 to 45 ms per frame off the main thread, and a saved 11 s clip had H.264 video and AAC sound. If the game has not exited 15 s after the result, the bench ends the process itself (some Linux drivers hang on exit after thousands of frames per second), so read the result from the log lines, not only from the exit code.

```csharp
ClipRecorder.CaptionProvider = () => currentJob?.Name;           // caption for the plain F9
var job = ClipRecorder.Instance.SaveClip("Tarp saved the roof");  // from code
ClipRecorder.ClipSaved += j => Debug.Log(j.Primary);
```

## Replay camera

**GameObject > AGES > Clips > Replay Camera.** **F10** turns it on: the game cameras are switched off and the replay camera takes over.

| Mode | Controls |
|---|---|
| Free | WASD move, Q and E down and up, Shift four times faster, wheel changes speed, right mouse look |
| Follow | right mouse orbit, wheel distance, **Tab** next object (the list on the component, plus the objects of the running replay) |
| Replay | with **AGES Replay** installed and a replay playing: Space play and pause, `,` and `.` jump 5 s, a slider scrubs |

Turning it off puts the game cameras back. The AGES Replay link is a small bridge assembly that only compiles when `com.twest.ages.replay` is installed; any other replay system can register an `IReplayTransport` with `ReplayTransports.Register`.

## Editor tools

- **Window > AGES > Clips > Clip Recorder**: live buffer, memory, main-thread and encoder cost, ffmpeg status, the last clip, buttons to save and open the folder.
- Inspectors for the recorder and the camera with Fix buttons (get ffmpeg, use the Player object, turn the camera off).
- **Tools > AGES > Clips > Open Clips Folder**; right-click a recorder: **AGES > Save Clip Now**.
- The Hub's Set up button adds a recorder and a replay camera to the open scene.

## Tests

`Tests/Editor/ClipsTests.cs`: the JPEG encoder (decoded again and checked for orientation, flip, crop and odd sizes), the ring buffer (time and memory limits, out-of-order frames, size changes), the AVI file layout, the audio ring (wrapping, mono and surround folding, time mapping), WAV files, saving with and without ffmpeg (MP4 header checked, caption drawn, sound track present), the orientation check, readback from a render texture, paths and the editor audit.
