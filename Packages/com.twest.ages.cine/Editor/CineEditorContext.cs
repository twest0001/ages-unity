// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// The sequence and playhead shared by the Cinematic Editor window and the Scene view overlay,
    /// so scrubbing in one moves the other.
    /// </summary>
    internal static class CineEditorContext
    {
        static CinematicSequence s_Sequence;
        static double s_Playhead;

        /// <summary>Raised when the sequence or the playhead changed; the argument is who changed it.</summary>
        public static event Action<object> Changed;

        public static double Playhead => s_Playhead;

        /// <summary>The sequence being edited, else the one of the selected player or asset.</summary>
        public static CinematicSequence Sequence
        {
            get
            {
                if (s_Sequence) return s_Sequence;
                if (Selection.activeObject is CinematicSequence s) return s;
                var go = Selection.activeGameObject;
                var p = go ? go.GetComponent<CinematicPlayer>() : null;
                return p ? p.sequence : null;
            }
        }

        public static void SetSequence(CinematicSequence sequence, object source)
        {
            if (s_Sequence == sequence) return;
            s_Sequence = sequence;
            Changed?.Invoke(source);
        }

        public static void SetPlayhead(double seconds, object source, bool scrubPlayer = true)
        {
            var sequence = Sequence;
            if (sequence)
            {
                double length = Math.Max(0, (sequence.endTick) / Math.Max(1e-9, sequence.TicksPerSecond));
                seconds = Math.Max(sequence.startTick / Math.Max(1e-9, sequence.TicksPerSecond), Math.Min(length, seconds));
            }
            s_Playhead = seconds;
            if (scrubPlayer && Application.isPlaying) Player?.SetTime(seconds, scrub: true);
            Changed?.Invoke(source);
        }

        /// <summary>The player (in Play mode) that plays the sequence, preferring the selected one.</summary>
        public static CinematicPlayer Player
        {
            get
            {
                var sequence = Sequence;
                if (!sequence) return null;
                var go = Selection.activeGameObject;
                var selected = go ? go.GetComponent<CinematicPlayer>() : null;
                if (selected && selected.sequence == sequence && selected.Instance != null) return selected;
                foreach (var p in UnityEngine.Object.FindObjectsByType<CinematicPlayer>(FindObjectsInactive.Exclude))
                    if (p.sequence == sequence && p.Instance != null) return p;
                return null;
            }
        }

        /// <summary>Seconds in one display frame.</summary>
        public static double FrameSeconds(CinematicSequence s)
            => s && s.displayRate.x > 0 ? (double)s.displayRate.y / s.displayRate.x : 1.0 / 30;

        public static string Format(double seconds)
        {
            int minutes = (int)(seconds / 60);
            return $"{minutes:00}:{seconds - minutes * 60:00.00}";
        }
    }
}
