// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Profiling;

namespace Ages.Playtest
{
    /// <summary>Frame times of the last frames (for the HUD) and a histogram of the whole session (for reports and telemetry).</summary>
    public sealed class FrameStats
    {
        public const int Window = 300;
        readonly float[] _recent = new float[Window];
        int _head, _count;
        readonly int[] _histogram = new int[201]; // 0..199 ms in 1 ms steps, the last bucket is 200 ms and more
        long _frames;
        double _sumMs;
        float _maxMs;
        readonly float[] _sorted = new float[Window];

        public float LastMs { get; private set; }
        public float AvgFps { get; private set; }
        public float LowFps { get; private set; }   // 1 % low of the recent window
        public float WorstMs { get; private set; }  // worst frame of the recent window
        public float PeakMemoryMiB { get; private set; }
        public float MemoryMiB { get; private set; }
        public float ManagedMiB { get; private set; }
        public long Frames => _frames;

        public void Add(float seconds)
        {
            float ms = seconds * 1000f;
            LastMs = ms;
            _recent[_head] = ms;
            _head = (_head + 1) % Window;
            if (_count < Window) _count++;
            _histogram[Mathf.Min(200, (int)ms)]++;
            _frames++;
            _sumMs += ms;
            if (ms > _maxMs) _maxMs = ms;
        }

        /// <summary>Recomputes the window figures and the memory numbers. Call a few times a second, not every frame.</summary>
        public void Update()
        {
            if (_count == 0) return;
            double sum = 0;
            for (int i = 0; i < _count; i++) { _sorted[i] = _recent[i]; sum += _recent[i]; }
            Array.Sort(_sorted, 0, _count);
            AvgFps = (float)(1000.0 / Math.Max(0.001, sum / _count));
            float p99 = _sorted[Mathf.Min(_count - 1, (int)(_count * 0.99f))];
            LowFps = 1000f / Mathf.Max(0.001f, p99);
            WorstMs = _sorted[_count - 1];
            MemoryMiB = Profiler.GetTotalAllocatedMemoryLong() / 1048576f;
            ManagedMiB = GC.GetTotalMemory(false) / 1048576f;
            PeakMemoryMiB = Mathf.Max(PeakMemoryMiB, MemoryMiB);
        }

        /// <summary>Frame time at index <paramref name="i"/>, oldest first.</summary>
        public float Recent(int i) => _recent[(_head - _count + i + Window * 2) % Window];
        public int RecentCount => _count;

        public FpsSummary Summary()
        {
            var s = new FpsSummary { frames = _frames };
            if (_frames == 0) return s;
            s.avg = (float)(1000.0 / Math.Max(0.001, _sumMs / _frames));
            s.min = 1000f / Mathf.Max(1f, _maxMs);
            long target = (long)Math.Ceiling(_frames * 0.99), run = 0;
            int bucket = 0;
            for (; bucket < _histogram.Length; bucket++) { run += _histogram[bucket]; if (run >= target) break; }
            s.low1 = 1000f / Mathf.Max(1f, bucket + 1);
            long slow = 0;
            for (int i = 34; i < _histogram.Length; i++) slow += _histogram[i];
            s.percentOver33ms = 100f * slow / _frames;
            return s;
        }
    }

    [Serializable]
    public struct FpsSummary
    {
        public long frames;
        public float avg;
        public float low1;
        public float min;
        public float percentOver33ms;
    }
}
