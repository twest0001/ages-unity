// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// The sequence and playhead shared by the Cinematic Editor window and the Scene view overlay,
    /// so scrubbing in one moves the other.
    /// </summary>
    [InitializeOnLoad]
    internal static class CineEditorContext
    {
        static CineEditorContext()
        {
            // Whatever ends the editor session of the scene puts the previewed values back first.
            AssemblyReloadEvents.beforeAssemblyReload += () => StopPreview();
            EditorApplication.playModeStateChanged += s => { if (s == PlayModeStateChange.ExitingEditMode) StopPreview();  };
            EditorSceneManager.sceneSaving += (_, __) => StopPreview();
            EditorSceneManager.sceneClosing += (_, __) => StopPreview();
            EditorApplication.quitting += () => StopPreview();
        }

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
            if (CinematicPreview.Active) CinematicPreview.Stop();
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
            else if (!Application.isPlaying && CinematicPreview.Active) PreviewScrub();
            Changed?.Invoke(source);
        }

        // ---- scrub preview outside Play mode ------------------------------------

        public static bool PreviewActive => CinematicPreview.Active;

        /// <summary>The scene player that previews the sequence: the selected one, else the first that uses it.</summary>
        public static CinematicPlayer ScenePlayer
        {
            get
            {
                var sequence = Sequence;
                if (!sequence) return null;
                var go = Selection.activeGameObject;
                var selected = go ? go.GetComponent<CinematicPlayer>() : null;
                if (selected && selected.sequence == sequence && selected.gameObject.scene.IsValid()) return selected;
                foreach (var p in UnityEngine.Object.FindObjectsByType<CinematicPlayer>(FindObjectsInactive.Exclude))
                    if (p.sequence == sequence && p.gameObject.scene.IsValid()) return p;
                return null;
            }
        }

        /// <summary>Start or stop the preview. Starting needs a scene player for the sequence; false if there is none.</summary>
        public static bool SetPreview(bool on, object source)
        {
            if (!on) { StopPreview(source); return true; }
            if (Application.isPlaying || CinematicPreview.Active) return CinematicPreview.Active;
            var player = ScenePlayer;
            if (player == null || !CinematicPreview.Start(player)) return false;
            PreviewScrub();
            Changed?.Invoke(source);
            return true;
        }

        public static void StopPreview(object source = null)
        {
            if (!CinematicPreview.Active) return;
            CinematicPreview.Stop();
            Changed?.Invoke(source);
        }

        static void PreviewScrub()
        {
            var player = CinematicPreview.Player;
            // An edit to the sequence makes the cooked copy stale: restore, then preview again.
            if (!CinematicPreview.IsCurrentFor(player))
            {
                CinematicPreview.Stop();
                if (!player || !CinematicPreview.Start(player)) { Changed?.Invoke(null); return; }
            }
            CinematicPreview.Scrub(s_Playhead);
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
