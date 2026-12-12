// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>How a ReplayPlayer buffers and plays.</summary>
    [CreateAssetMenu(menuName = "AGES/Replay/Player Settings", fileName = "ReplayPlayerSettings")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplaySettings.png")]
    [HelpURL(ReplayDocs.Url)]
    [Ages.EditorKit.AgesDefaultAsset("Replay")]
    public sealed class ReplayPlayerSettings : ScriptableObject
    {
        [Tooltip("File sources: how far ahead of the playhead data is requested."), Min(0.5f), AgesUnit("s")]
        public float bufferAhead = 5f;

        [Tooltip("Cap for buffered chunks and the player's copy of the world."), Min(16), AgesUnit("MiB")]
        public int memoryBudgetMiB = 128;

        [Tooltip("Time a seek may spend fast-forwarding per frame; 0 = finish in one call."), Min(0f), AgesUnit("ms")]
        public float fastForwardBudgetMs = 8f;

        [Tooltip("Blend between recorded ticks.")]
        public bool interpolate = true;

        [Tooltip("Refuse replays whose game protocol number differs.")]
        public bool strictVersion = false;

        [Tooltip("The game protocol number checked when strict."), Min(0)]
        public int gameProtocol = 0;
    }
}
