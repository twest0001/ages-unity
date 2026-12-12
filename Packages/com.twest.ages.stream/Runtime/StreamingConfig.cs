// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Mirrors ages_stream_config; the defaults are config_default's.</summary>
    [Serializable]
    public sealed unsafe class StreamingConfig
    {
        [Tooltip("Stream proxy cells, simplified stand-ins for cells that are not loaded.")]
        public bool proxies = true;
        [Tooltip("Skip the query while sources and layers have not changed.")]
        public bool skipUnchanged = true;
        [Tooltip("Allow sources that need cells critically to block the game until those cells are ready.")]
        public bool blockOnSlow = true;
        [Tooltip("Most cells loading at the same time; always-loaded cells and blocking frames are exempt.")]
        [Min(1)] public int maxLoadsInFlight = 4;
        [Min(0), Tooltip("0 = unlimited.")] public int maxActivatesPerFrame = 2;
        [Min(0), Tooltip("0 = unlimited.")] public int maxDeactivatesPerFrame;
        [Min(0), Tooltip("0 = unlimited.")] public int maxUnloadsPerFrame;
        [Tooltip("Frames a proxy is prepared, hidden, before it is shown; 0 means no warmup.")]
        [Min(0)] public int proxyWarmupFrames = 5;
        [Tooltip("Frames a cell stays loaded at least before it may unload again; 0 adds no delay.")]
        [Min(0)] public int minResidentFrames;
        [Tooltip("Frames to wait after a failed load before trying again.")]
        [Min(0)] public int retryDelayFrames = 30;
        [Min(0f), Tooltip("Above 1 keeps loaded cells longer than the loading range.")]
        public float unloadRangeScale = 1f;
        [Tooltip("Streaming counts as slow when the lowest load ratio of wanted but not yet visible cells falls below this.")]
        [Min(0f)] public float slowRatio = 0.25f;
        [Tooltip("Factor on the slow ratio at which the slow-streaming warning is raised.")]
        [Min(0f)] public float slowWarningFactor = 2f;
        [Tooltip("Blocking sources hold back the game when the load ratio of wanted cells falls below this.")]
        [Min(0f)] public float blockRatio = 0.25f;
        [Tooltip("Factor on the block ratio at which the blocking warning is raised.")]
        [Min(0f)] public float blockWarningFactor = 2f;
        [Tooltip("A source jump of this many meters counts as a teleport and resets its velocity.")]
        [Min(0f), AgesUnit("m")] public float teleportDistanceMeters = 100f;
        [Tooltip("Source movement below this many meters does not trigger a new streaming query.")]
        [Min(0f), AgesUnit("m")] public float quantizeLocationMeters = 4f;
        [Tooltip("Source turning below this angle in radians does not trigger a new streaming query.")]
        [Min(0f), AgesUnit("rad")] public float quantizeRotation = 10f * Mathf.PI / 180f;
        [Tooltip("A gap this many seconds long resets a source's velocity history.")]
        [Min(0f), AgesUnit("s")] public float velocityResetTime = 5f;

        /// <summary>Writes every mirrored field over `c` (which holds config_default's result).</summary>
        internal void Apply(ref AgesStreamConfig c)
        {
            c.flags = (proxies ? AgesStreamH.AGES_STREAM_CFG_PROXIES : 0) |
                      (skipUnchanged ? AgesStreamH.AGES_STREAM_CFG_SKIP_UNCHANGED : 0) |
                      (blockOnSlow ? AgesStreamH.AGES_STREAM_CFG_BLOCK_ON_SLOW : 0);
            c.max_loads_in_flight = (uint)Mathf.Max(0, maxLoadsInFlight);
            c.max_activates_per_frame = (uint)Mathf.Max(0, maxActivatesPerFrame);
            c.max_deactivates_per_frame = (uint)Mathf.Max(0, maxDeactivatesPerFrame);
            c.max_unloads_per_frame = (uint)Mathf.Max(0, maxUnloadsPerFrame);
            c.proxy_warmup_frames = (uint)Mathf.Max(0, proxyWarmupFrames);
            c.min_resident_frames = (uint)Mathf.Max(0, minResidentFrames);
            c.retry_delay_frames = (uint)Mathf.Max(0, retryDelayFrames);
            c.unload_range_scale = unloadRangeScale;
            c.slow_ratio = slowRatio;
            c.slow_warning_factor = slowWarningFactor;
            c.block_ratio = blockRatio;
            c.block_warning_factor = blockWarningFactor;
            c.teleport_distance_m = teleportDistanceMeters;
            c.quantize_location_m = quantizeLocationMeters;
            c.quantize_rotation = quantizeRotation;
            c.velocity_reset_time = velocityResetTime;
        }
    }
}
