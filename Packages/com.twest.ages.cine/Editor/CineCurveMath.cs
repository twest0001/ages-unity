// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// What the curve view draws and edits, with no UI. Evaluation follows the library's rules for
    /// constant, linear and cubic keys (value per tick tangents, handles at a third of the interval),
    /// and the automatic tangent rule. Weighted tangents draw as unweighted, and cycling extrapolation
    /// draws as constant; the library still plays them correctly.
    /// </summary>
    internal static class CineCurveMath
    {
        /// <summary>Slopes of every key, as the library would set them (value per tick).</summary>
        public static void Tangents(IList<CineKey> keys, double[] arrive, double[] leave)
        {
            int n = keys.Count;
            for (int i = 0; i < n; i++)
            {
                var k = keys[i];
                arrive[i] = k.arriveTangent;
                leave[i] = k.leaveTangent;
            }
            for (int i = 0; i < n; i++)
            {
                var k = keys[i];
                if (k.interpolation == CineInterpolation.Linear && n > 1)
                {
                    if (i > 0) arrive[i] = Slope(keys[i - 1], k);
                    if (i < n - 1) leave[i] = Slope(k, keys[i + 1]);
                }
                else if (k.interpolation == CineInterpolation.Cubic
                         && (k.tangent == CineTangent.Auto || k.tangent == CineTangent.SmartAuto))
                {
                    double t = i == 0 || i == n - 1 ? 0 : AutoTangent(keys[i - 1], k, keys[i + 1]);
                    arrive[i] = leave[i] = t;
                }
            }
        }

        static double TicksBetween(CineKey a, CineKey b) => Math.Max(1e-4, (double)b.tick - a.tick);
        static double Slope(CineKey a, CineKey b) => (b.value - a.value) / TicksBetween(a, b);
        static int SignNoZero(double v) => v > 0 ? -1 : 1;

        static double AutoTangent(CineKey prev, CineKey key, CineKey next)
        {
            if (key.tick - (long)prev.tick <= 2 && next.tick - (long)key.tick <= 2) return 0;
            if (key.tick - (long)prev.tick <= 2) return Slope(key, next);
            if (next.tick - (long)key.tick <= 2) return Slope(prev, key);
            bool between = (key.value > prev.value && key.value < next.value)
                           || (key.value < prev.value && key.value > next.value);
            if (!between) return 0;
            double tangent = (next.value - prev.value) / TicksBetween(prev, next);
            double two3 = 2.0 / 3.0;
            double prevSlope = (key.value - prev.value) / (two3 * TicksBetween(prev, key));
            double nextSlope = (next.value - key.value) / (two3 * TicksBetween(key, next));
            if (SignNoZero(prevSlope) != SignNoZero(nextSlope) || SignNoZero(tangent) != SignNoZero(nextSlope)) return 0;
            return nextSlope >= 0 ? Math.Min(Math.Min(tangent, nextSlope), prevSlope)
                                  : Math.Max(Math.Max(tangent, nextSlope), prevSlope);
        }

        /// <summary>Value of the channel at `tick`; the default (or 0) when it has no keys.</summary>
        public static double Evaluate(CineChannel channel, double tick)
        {
            var keys = channel.keys;
            if (keys.Count == 0) return channel.hasDefault ? channel.defaultValue : 0;
            var arrive = new double[keys.Count];
            var leave = new double[keys.Count];
            Tangents(keys, arrive, leave);
            return Evaluate(channel, tick, arrive, leave);
        }

        public static double Evaluate(CineChannel channel, double tick, double[] arrive, double[] leave)
        {
            var keys = channel.keys;
            int n = keys.Count;
            if (n == 0) return channel.hasDefault ? channel.defaultValue : 0;
            if (tick <= keys[0].tick)
                return channel.preExtrapolation == CineExtrapolation.Linear && n > 1
                    ? keys[0].value + arrive[0] * (tick - keys[0].tick) : keys[0].value;
            if (tick >= keys[n - 1].tick)
                return channel.postExtrapolation == CineExtrapolation.Linear && n > 1
                    ? keys[n - 1].value + leave[n - 1] * (tick - keys[n - 1].tick) : keys[n - 1].value;
            int i = 0;
            while (i < n - 2 && keys[i + 1].tick <= tick) i++;
            var a = keys[i];
            var b = keys[i + 1];
            double dx = (double)b.tick - a.tick;
            if (dx <= 0) return b.value;
            double alpha = (tick - a.tick) / dx;
            var mode = a.interpolation;
            if (mode == CineInterpolation.Linear && b.interpolation == CineInterpolation.Cubic) mode = CineInterpolation.Cubic;
            switch (mode)
            {
                case CineInterpolation.Constant: return a.value;
                case CineInterpolation.Linear: return a.value + (b.value - a.value) * alpha;
                default:
                    double c1 = a.value + leave[i] * dx / 3.0, c2 = b.value - arrive[i + 1] * dx / 3.0, u = 1 - alpha;
                    return u * u * u * a.value + 3 * u * u * alpha * c1 + 3 * u * alpha * alpha * c2 + alpha * alpha * alpha * b.value;
            }
        }

        /// <summary>Lowest and highest value drawn for the channels, with a margin; never empty.</summary>
        public static void ValueRange(IEnumerable<CineChannel> channels, out double min, out double max)
        {
            min = double.MaxValue; max = double.MinValue;
            foreach (var c in channels)
            {
                foreach (var k in c.keys) { min = Math.Min(min, k.value); max = Math.Max(max, k.value); }
                if (c.keys.Count == 0 && c.hasDefault) { min = Math.Min(min, c.defaultValue); max = Math.Max(max, c.defaultValue); }
            }
            if (min > max) { min = 0; max = 1; }
            if (max - min < 1e-6) { min -= 0.5; max += 0.5; }
            double pad = (max - min) * 0.1;
            min -= pad; max += pad;
        }
    }

    /// <summary>Edits of single keys and tangent handles, shared by the curve view and its tests.</summary>
    internal static class CineCurveEdit
    {
        /// <summary>Length in ticks of the handles of a key: a third of the interval toward the neighbour.</summary>
        public static double HandleTicks(IList<CineKey> keys, int index, bool leave, double fallback)
        {
            int other = leave ? index + 1 : index - 1;
            if (other < 0 || other >= keys.Count) return fallback / 3.0;
            return Math.Max(1, Math.Abs((double)keys[other].tick - keys[index].tick)) / 3.0;
        }

        /// <summary>Move a key in time and value; it keeps its place in the order, and cannot pass its neighbours.</summary>
        public static int MoveKey(CineChannel channel, int index, int tick, double value)
        {
            var keys = channel.keys;
            var k = keys[index];
            int lo = index > 0 ? keys[index - 1].tick + 1 : int.MinValue;
            int hi = index < keys.Count - 1 ? keys[index + 1].tick - 1 : int.MaxValue;
            k.tick = Math.Max(lo, Math.Min(hi, tick));
            k.value = value;
            keys[index] = k;
            return index;
        }

        /// <summary>
        /// Drag a handle to (tick, value). The tangent follows the handle; the key becomes a user key
        /// (or a broken key when only one side moved and the other already differed).
        /// </summary>
        public static void DragHandle(CineChannel channel, int index, bool leave, double handleTick, double handleValue,
                                      double[] currentArrive, double[] currentLeave)
        {
            var keys = channel.keys;
            var k = keys[index];
            double dt = handleTick - k.tick;
            // A leave handle stays to the right of the key, an arrive handle to the left.
            if (leave) dt = Math.Max(1e-3, dt); else dt = Math.Min(-1e-3, dt);
            float slope = (float)((handleValue - k.value) / dt);
            if (k.interpolation != CineInterpolation.Cubic) k.interpolation = CineInterpolation.Cubic;
            // Both sides keep what they showed; only the dragged one changes.
            k.arriveTangent = (float)currentArrive[index];
            k.leaveTangent = (float)currentLeave[index];
            if (leave) k.leaveTangent = slope; else k.arriveTangent = slope;
            if (k.tangent == CineTangent.Break)
            {
                // stays broken
            }
            else if (k.tangent == CineTangent.User)
            {
                // The sides move together, as in a smooth user key.
                k.arriveTangent = k.leaveTangent = slope;
            }
            else
            {
                k.tangent = CineTangent.User;
                k.arriveTangent = k.leaveTangent = slope;
            }
            k.weightedArrive = k.weightedLeave = false;
            keys[index] = k;
        }

        public static void SetInterpolation(CineChannel channel, int index, CineInterpolation mode)
        {
            var k = channel.keys[index];
            k.interpolation = mode;
            if (mode == CineInterpolation.Cubic && k.tangent == CineTangent.User && k.arriveTangent == 0 && k.leaveTangent == 0)
                k.tangent = CineTangent.Auto;
            channel.keys[index] = k;
        }

        public static void SetTangentMode(CineChannel channel, int index, CineTangent mode, double[] arrive, double[] leave)
        {
            var k = channel.keys[index];
            k.interpolation = CineInterpolation.Cubic;
            // Going from automatic to a hand-set mode keeps the slopes the curve already had.
            if (k.tangent != CineTangent.User && k.tangent != CineTangent.Break)
            {
                k.arriveTangent = (float)arrive[index];
                k.leaveTangent = (float)leave[index];
            }
            k.tangent = mode;
            channel.keys[index] = k;
        }

        public static void AddKey(CineChannel channel, int tick, double value)
        {
            channel.keys.RemoveAll(k => k.tick == tick);
            channel.keys.Add(new CineKey { tick = tick, value = value, interpolation = CineInterpolation.Cubic, tangent = CineTangent.Auto });
            channel.keys.Sort((a, b) => a.tick.CompareTo(b.tick));
        }
    }

    /// <summary>The camera shot a sequence shows at a time: the camera cut with the highest order.</summary>
    internal static class CineShots
    {
        public static bool ShotAt(CinematicSequence sequence, int tick, out string shot, out int binding)
        {
            shot = null; binding = -1;
            if (!sequence) return false;
            int best = int.MinValue;
            foreach (var track in sequence.tracks)
            {
                if (track.type != CineTrackType.CameraCut || track.muted) continue;
                foreach (var s in track.sections)
                {
                    if (!s.active || tick < s.startTick || tick >= s.endTick || s.order < best) continue;
                    best = s.order;
                    binding = s.cameraBinding;
                }
            }
            if (binding < 0) return false;
            shot = binding < sequence.bindings.Count ? sequence.bindings[binding].name : "Camera " + binding;
            return true;
        }
    }

    /// <summary>Which assets a track takes by drag and drop, and the section a drop creates.</summary>
    internal static class CineDrop
    {
        public static bool TrackFor(UnityEngine.Object o, out CineTrackType type)
        {
            switch (o)
            {
                case AnimationClip _: type = CineTrackType.Animation; return true;
                case AudioClip _: type = CineTrackType.Audio; return true;
                case CinematicSequence _: type = CineTrackType.Sequence; return true;
                default: type = default; return false;
            }
        }

        public static bool Accepts(CineTrackType track, UnityEngine.Object o) => TrackFor(o, out var t) && t == track;

        /// <summary>Length of the dropped asset in ticks.</summary>
        public static int LengthTicks(CinematicSequence owner, UnityEngine.Object o)
        {
            double tps = owner.TicksPerSecond;
            switch (o)
            {
                case AnimationClip a: return Math.Max(1, (int)Math.Round(a.length * tps));
                case AudioClip c: return Math.Max(1, (int)Math.Round(c.length * tps));
                case CinematicSequence s: return Math.Max(1, s.endTick - s.startTick);
                default: return (int)tps;
            }
        }

        /// <summary>The first row where [start, end) overlaps no section of the track.</summary>
        public static int FreeRow(CineTrack track, int start, int end)
        {
            for (int row = 0; ; row++)
            {
                bool free = true;
                foreach (var s in track.sections)
                    if (s.row == row && s.startTick < end && start < s.endTick) { free = false; break; }
                if (free) return row;
            }
        }

        /// <summary>Add a section holding `o` at `tick`; returns the section.</summary>
        public static CineSection AddSection(CinematicSequence owner, CineTrack track, UnityEngine.Object o, int tick)
        {
            int length = LengthTicks(owner, o);
            var section = new CineSection { startTick = tick, endTick = tick + length };
            switch (o)
            {
                case AnimationClip a: section.animationClip = a; break;
                case AudioClip c: section.audioClip = c; break;
                case CinematicSequence s: section.sequence = s; break;
            }
            section.row = FreeRow(track, section.startTick, section.endTick);
            section.order = section.row;
            track.sections.Add(section);
            return section;
        }

        /// <summary>
        /// Drop assets on one track: those it accepts become sections one after another from `tick`.
        /// Returns how many were added.
        /// </summary>
        public static int DropOnTrack(CinematicSequence owner, int trackIndex, IEnumerable<UnityEngine.Object> objects, int tick)
        {
            var track = owner.tracks[trackIndex];
            int added = 0;
            foreach (var o in objects)
            {
                if (!o || !Accepts(track.type, o)) continue;
                var s = AddSection(owner, track, o, tick);
                tick = s.endTick;
                added++;
            }
            return added;
        }

        /// <summary>Drop assets where there is no lane: each kind gets a new track (one per kind). Returns tracks made.</summary>
        public static int DropOnEmpty(CinematicSequence owner, IEnumerable<UnityEngine.Object> objects, int tick, bool masterBindingIsLast = true)
        {
            var made = new Dictionary<CineTrackType, int>();
            var next = new Dictionary<CineTrackType, int>();
            int tracks = 0;
            foreach (var o in objects)
            {
                if (!o || !TrackFor(o, out var type)) continue;
                if (!made.TryGetValue(type, out int index))
                {
                    int binding = -1;
                    if (type != CineTrackType.Sequence)
                    {
                        if (owner.bindings.Count == 0) owner.bindings.Add(new CineBinding { name = "Actor", parent = -1 });
                        binding = masterBindingIsLast ? owner.bindings.Count - 1 : 0;
                    }
                    owner.tracks.Add(new CineTrack { type = type, binding = binding });
                    index = owner.tracks.Count - 1;
                    made[type] = index;
                    next[type] = tick;
                    tracks++;
                }
                var s = AddSection(owner, owner.tracks[index], o, next[type]);
                next[type] = s.endTick;
            }
            return tracks;
        }
    }
}
