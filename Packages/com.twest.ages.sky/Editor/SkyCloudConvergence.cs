// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky.Components;
using UnityEditor;
using UnityEditorInternal;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// The Scene and Game views repaint only when something changes, so the cloud reconstruction would
    /// keep a single noisy frame. While a camera is still and the clouds have not settled, this repaints
    /// the views, about thirty times a second, and stops by itself when they have.
    /// </summary>
    [InitializeOnLoad]
    static class SkyCloudConvergence
    {
        const double Interval = 1.0 / 30.0;
        static double s_Last;

        static SkyCloudConvergence() => EditorApplication.update += Tick;

        static void Tick()
        {
            var env = AgesSkyEnvironment.Active;
            if (env == null || !env.IsReady || !env.CloudsConverging) return;
            double now = EditorApplication.timeSinceStartup;
            if (now - s_Last < Interval) return;
            s_Last = now;
            SceneView.RepaintAll();
            InternalEditorUtility.RepaintAllViews();
        }
    }
}
