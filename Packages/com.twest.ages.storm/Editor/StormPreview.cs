// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Storm.Editor
{
    /// <summary>
    /// Live preview of a storm in the editor: scrub or play the director with the scene view updating. The scene
    /// is put back (clouds, wind, water, rain) before a save, a Play mode change, a script reload or a scene change.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class StormPreview
    {
        static StormDirector s_Director;
        static double s_Last;
        static bool s_Hooked;

        public static StormDirector Current => s_Director;
        public static bool IsActive => s_Director != null && s_Director.IsPreviewing;

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            EditorSceneManager.sceneSaving += (_, __) => Stop();
            EditorSceneManager.sceneClosing += (_, __) => Stop();
            EditorSceneManager.sceneOpening += (_, __) => Stop();
            AssemblyReloadEvents.beforeAssemblyReload += Stop;
            EditorApplication.quitting += Stop;
            EditorApplication.playModeStateChanged += _ => Stop();
        }

        /// <summary>Starts previewing: drivers apply the storm to the scene.</summary>
        public static void Begin(StormDirector director)
        {
            if (director == null || Application.isPlaying) return;
            if (s_Director != director) Stop();
            s_Director = director;
            director.BeginPreview();
            RefreshViews();
        }

        public static void Scrub(StormDirector director, float seconds)
        {
            if (Application.isPlaying) { director.Scrub(seconds); return; }
            Begin(director);
            director.Scrub(seconds);
            RefreshViews();
        }

        public static void Play(StormDirector director)
        {
            if (Application.isPlaying) { director.Play(); return; }
            Begin(director);
            director.Play();
            s_Last = EditorApplication.timeSinceStartup;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        public static void Pause(StormDirector director)
        {
            director.Pause();
            EditorApplication.update -= Update;
        }

        /// <summary>Ends the preview and puts the scene back.</summary>
        public static void Stop()
        {
            EditorApplication.update -= Update;
            var d = s_Director;
            s_Director = null;
            if (d != null) d.EndPreview();
        }

        static void Update()
        {
            var d = s_Director;
            if (d == null || !d.IsPreviewing) { EditorApplication.update -= Update; return; }
            double now = EditorApplication.timeSinceStartup;
            float dt = Mathf.Min(0.1f, (float)(now - s_Last));
            s_Last = now;
            if (d.IsPlaying) d.Tick(dt);
            RefreshViews();
        }

        static void RefreshViews()
        {
            EditorApplication.QueuePlayerLoopUpdate();
            SceneView.RepaintAll();
        }
    }
}
