// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// Every gust and lightning strike of one timeline and seed, worked out up front. It is a pure function
    /// of the timeline and the seed, so scrubbing back and forth shows the same storm and a second player
    /// who uses the same seed sees the same gusts at the same times.
    /// </summary>
    public sealed class StormSchedule
    {
        public readonly List<StormGust> Gusts = new List<StormGust>();
        public readonly List<StormStrike> Strikes = new List<StormStrike>();
        public int Seed { get; private set; }

        const float StrikeStep = 0.5f;

        public static StormSchedule Build(StormTimeline timeline, int seed)
        {
            var s = new StormSchedule { Seed = seed };
            if (timeline == null) return s;
            s.BuildGusts(timeline, seed);
            s.BuildStrikes(timeline, seed);
            return s;
        }

        void BuildGusts(StormTimeline tl, int seed)
        {
            var rng = new StormRandom(seed, 1);
            float total = tl.TotalDuration;
            float t = rng.Range(1f, 4f);
            var g = tl.gusts;
            while (t < total)
            {
                tl.ValuesAt(t, out var v);
                float intensity = v.gustiness * Mathf.Clamp01(v.windSpeed / Mathf.Max(0.1f, g.fullGustSpeed));
                if (intensity < 0.02f) { t += 2f; continue; }
                float duration = rng.Range(g.durationRange.x, g.durationRange.y);
                float peak = 1f + rng.Range(g.peakMultiplierRange.x, g.peakMultiplierRange.y) * Mathf.Min(1f, 0.4f + intensity);
                float dir = rng.Range(-g.directionJitterDeg, g.directionJitterDeg);
                Gusts.Add(new StormGust(t, duration, peak, dir));
                float meanGap = 60f / Mathf.Max(0.05f, g.gustsPerMinute * intensity);
                t += duration + g.minimumGapSeconds + rng.Range(0.4f, 1.6f) * meanGap;
            }
        }

        void BuildStrikes(StormTimeline tl, int seed)
        {
            var rng = new StormRandom(seed, 2);
            float total = tl.TotalDuration;
            var l = tl.lightning;
            for (float t = 0f; t < total; t += StrikeStep)
            {
                tl.ValuesAt(t, out var v);
                float p = v.lightningPerMinute / 60f * StrikeStep;
                // Draw all values every step so a change of rate does not shift later strikes.
                float roll = rng.Value(), az = rng.Range(0f, 360f), dist = rng.Value(), inten = rng.Value(), flash = rng.Value();
                if (roll >= p) continue;
                // Close strikes are rare: bias toward far.
                float distance = Mathf.Lerp(l.distanceRangeM.x, l.distanceRangeM.y, Mathf.Sqrt(dist));
                int flashes = flash < 0.45f ? 1 : flash < 0.85f ? 2 : 3;
                Strikes.Add(new StormStrike(t, az, distance, Mathf.Lerp(0.55f, 1f, inten), flashes));
            }
        }

        /// <summary>Index of the gust that is blowing or the last one that has started; -1 before the first.</summary>
        public int GustIndexAt(float time)
        {
            int lo = 0, hi = Gusts.Count - 1, r = -1;
            while (lo <= hi)
            {
                int mid = (lo + hi) >> 1;
                if (Gusts[mid].Start <= time) { r = mid; lo = mid + 1; } else hi = mid - 1;
            }
            return r;
        }

        /// <summary>Index of the first gust that starts after <paramref name="time"/>; Count when none.</summary>
        public int NextGustIndex(float time) => GustIndexAt(time) + 1;

        public int StrikeIndexAt(float time)
        {
            int lo = 0, hi = Strikes.Count - 1, r = -1;
            while (lo <= hi)
            {
                int mid = (lo + hi) >> 1;
                if (Strikes[mid].Time <= time) { r = mid; lo = mid + 1; } else hi = mid - 1;
            }
            return r;
        }
    }

    [Serializable]
    public sealed class StormGustSettings
    {
        [Min(0f), Tooltip("Gusts per minute at full gustiness and full-gale wind. Fewer gusts in lighter wind.")]
        public float gustsPerMinute = 6f;
        [Tooltip("Shortest and longest gust in seconds.")]
        public Vector2 durationRange = new Vector2(2f, 6f);
        [Tooltip("How much stronger than the steady wind a gust gets: 0.5 means up to 50% stronger.")]
        public Vector2 peakMultiplierRange = new Vector2(0.3f, 0.9f);
        [Min(0f), Tooltip("Gusts turn the wind by up to this many degrees either way.")]
        public float directionJitterDeg = 20f;
        [Min(0f), Tooltip("Quiet seconds between the end of one gust and the start of the next.")]
        public float minimumGapSeconds = 1.5f;
        [Min(0.1f), Tooltip("Wind speed at which gusts reach their full rate.")]
        public float fullGustSpeed = 20f;
        [Min(0), Tooltip("Gust countdown events start this many seconds before a gust (one event per second).")]
        public int countdownSeconds = 5;
    }

    [Serializable]
    public sealed class StormLightningSettings
    {
        [Tooltip("Nearest and farthest strike in meters. Thunder follows the flash by distance divided by 343 m/s.")]
        public Vector2 distanceRangeM = new Vector2(300f, 6000f);
    }
}
