// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.InputSystem;

namespace Ages.Clips
{
    /// <summary>Settings of the clip recorder.</summary>
    [Serializable]
    public sealed class ClipSettings
    {
        [Tooltip("How many seconds the ring buffer keeps. A saved clip is at most this long.")]
        [Range(5f, 120f)] public float bufferSeconds = 30f;

        [Tooltip("Frames per second stored in the buffer. 20 to 30 is plenty for a shareable clip.")]
        [Range(10, 60)] public int framesPerSecond = 24;

        [Tooltip("Height in pixels of the stored frames (the width follows the screen shape). The screen is scaled down to this; it is never scaled up.")]
        [Range(240, 2160)] public int captureHeight = 720;

        [Tooltip("JPEG quality of stored frames, 1 to 100. Higher is sharper and uses more memory.")]
        [Range(30, 95)] public int jpegQuality = 75;

        [Tooltip("Upper limit of the buffer in MiB. The oldest frames go first, so the clip may be shorter than the buffer length on a busy screen.")]
        [Range(32, 2048)] public int maxMemoryMiB = 256;

        [Tooltip("Also keep a 9:16 crop that follows the subject, so a vertical clip can be saved for phones and short-video sites.")]
        public bool recordVertical = true;

        [Tooltip("Seconds the vertical crop takes to catch up with the subject. Smaller is snappier, larger is calmer.")]
        [Range(0.05f, 2f)] public float cropFollowSeconds = 0.35f;

        [Tooltip("Key that saves a clip of the last seconds. Hold Shift with it to type a caption first.")]
        public Key saveKey = Key.F9;

        [Tooltip("Start recording when the component starts.")]
        public bool recordOnStart = true;

        [Tooltip("Folder for saved clips. Empty uses the Videos folder of the current user (AGES Clips / product name), or the game data folder when there is none. The environment variable AGES_CLIPS_DIR overrides it.")]
        public string folder = "";

        [Tooltip("Path of the ffmpeg program that turns the buffer into MP4. Empty looks at the environment variable AGES_FFMPEG, then next to the game, then on the PATH. Without ffmpeg the clip is saved as an MJPEG .avi file.")]
        public string ffmpegPath = "";

        [Tooltip("H.264 quality for MP4 output (lower is better, 18 to 28 is the usual range).")]
        [Range(14, 35)] public int mp4Crf = 23;

        [Tooltip("Also keep the game's sound (what the AudioListener hears) and put it in the saved MP4. Needs ffmpeg; without it the sound is saved as a .wav next to the clip.")]
        public bool recordAudio = true;

        [Tooltip("AAC bit rate of the clip's sound in kilobits per second.")]
        [Range(64, 256)] public int audioKbps = 128;

        [Tooltip("Show a short message on screen when a clip is saved.")]
        public bool showToast = true;
    }
}
