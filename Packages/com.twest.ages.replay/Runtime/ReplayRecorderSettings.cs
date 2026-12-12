// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Replay
{
    public enum ReplayStorage
    {
        File = (int)AgesReplayH.AGES_REPLAY_STORAGE_FILE_OPS,
        MemoryRing = (int)AgesReplayH.AGES_REPLAY_STORAGE_MEMORY_RING,
    }

    [Serializable]
    public struct ReplayMetadata
    {
        [Tooltip("Name of the metadata entry.")]
        public string key;
        [Tooltip("Value of the metadata entry.")]
        public string value;
    }

    /// <summary>How a ReplayRecorder stores what it records.</summary>
    [CreateAssetMenu(menuName = "AGES/Replay/Recorder Settings", fileName = "ReplayRecorderSettings")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplaySettings.png")]
    [HelpURL(ReplayDocs.Url)]
    [Ages.EditorKit.AgesDefaultAsset("Replay")]
    public sealed class ReplayRecorderSettings : ScriptableObject
    {
        [Tooltip("File: write an .agrp file while recording. Memory ring: keep the last seconds in memory (kill-cam, clips).")]
        public ReplayStorage storage = ReplayStorage.File;

        [Tooltip("A keyframe is written this often; seeking starts from the one before the target."), Min(0.5f), AgesUnit("s")]
        public float keyframeInterval = 10f;

        [Tooltip("A data chunk is closed (compressed and written) this often."), Min(0.1f), AgesUnit("s")]
        public float chunkInterval = 1f;

        [Tooltip("Memory ring: the window kept. File: also keep this much in memory for kill-cams and clips (0 = nothing)."), Min(0f), AgesUnit("s")]
        public float ringSeconds = 0f;

        [Tooltip("Keyframes between full ones hold only the objects that changed (smaller files).")]
        public bool deltaKeyframes = true;

        [Tooltip("With delta keyframes, every Nth keyframe is a full one."), Min(1)]
        public int fullKeyframeEvery = 6;

        [Tooltip("zstd compression level; higher is smaller and slower."), Range(1, 19)]
        public int compressionLevel = 3;

        [Tooltip("Record every Nth network or recorder tick."), Min(1)]
        public int recordEveryNTicks = 1;

        [Tooltip("Ticks per second when no network source drives the recorder."), Min(1), AgesUnit("Hz")]
        public int tickRate = 30;

        [Tooltip("Frames beyond this much recorder memory are refused (delayed, not lost)."), Min(16), AgesUnit("MiB")]
        public int memoryBudgetMiB = 256;

        [Tooltip("Your protocol number; a player with strict version refuses other values."), Min(0)]
        public int gameProtocol = 0;

        [Tooltip("Written into the file header. Empty: Application.version.")]
        public string gameVersion = "";

        [Tooltip("Key/value pairs written into the file header.")]
        public ReplayMetadata[] metadata = Array.Empty<ReplayMetadata>();

        public NativeRecorderOptions ToOptions(string friendlyName)
        {
            var pairs = new (string, string)[metadata?.Length ?? 0];
            for (int i = 0; i < pairs.Length; i++) pairs[i] = (metadata[i].key, metadata[i].value);
            double keyframes = Math.Max(0.5, keyframeInterval);
            double ring = Math.Max(0, ringSeconds);
            if (storage == ReplayStorage.MemoryRing) ring = Math.Max(ring, keyframes);
            return new NativeRecorderOptions
            {
                Storage = (uint)storage,
                Flags = deltaKeyframes ? AgesReplayH.AGES_REPLAY_RECF_DELTA_KEYFRAMES : 0u,
                KeyframeIntervalS = keyframes,
                ChunkIntervalS = chunkInterval,
                RingSeconds = ring,
                FullKeyframeEvery = (uint)Math.Max(1, fullKeyframeEvery),
                TickRate = (uint)Math.Max(1, tickRate / Math.Max(1, recordEveryNTicks)),
                GameProtocol = (uint)gameProtocol,
                MemoryBudgetBytes = (ulong)Math.Max(16, memoryBudgetMiB) << 20,
                CompressionLevel = compressionLevel,
                FriendlyName = friendlyName,
                GameVersion = string.IsNullOrEmpty(gameVersion) ? Application.version : gameVersion,
                Metadata = pairs,
            };
        }
    }

    /// <summary>Where the package documentation lives (HelpURL of its components).</summary>
    public static class ReplayDocs
    {
        public const string Url = "Packages/com.twest.ages.replay/Documentation~/index.md";
    }
}
