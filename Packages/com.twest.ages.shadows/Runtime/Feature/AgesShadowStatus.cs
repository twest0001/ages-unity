// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What virtual shadow maps did for each camera on its last render, with a plain
// reason when it did nothing. The camera inspector, the Hub and the tests read it.
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Shadows
{
    public enum AgesShadowCameraState
    {
        /// <summary>The camera has not rendered with the feature yet.</summary>
        Unknown,
        /// <summary>Virtual shadow maps shadow this camera.</summary>
        Applied,
        /// <summary>The feature ran but nothing was projected (no shadow light in view, no pages yet, no GPU support).</summary>
        NotProjected,
        /// <summary>The feature skipped this camera on purpose (preview, reflection probe or overlay camera).</summary>
        Skipped,
        /// <summary>
        /// Virtual shadow maps shadow this camera, but the light that casts them does not reach its view (clouds over the sun,
        /// intensity 0, a faint Shadow Strength), so no shadow can be seen. The reason says which.
        /// </summary>
        Hidden,
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesShadowStatus
    {
        public struct Entry
        {
            public AgesShadowCameraState State;
            public string Reason;
            public int Frame;
        }

        static readonly Dictionary<Camera, Entry> s_Cameras = new Dictionary<Camera, Entry>();
        static readonly List<Camera> s_Dead = new List<Camera>();

        public static void Set(Camera camera, AgesShadowCameraState state, string reason = "")
        {
            if (camera == null) return;
            s_Cameras[camera] = new Entry { State = state, Reason = reason ?? "", Frame = Time.frameCount };
        }

        public static bool TryGet(Camera camera, out Entry entry)
        {
            entry = default;
            return camera != null && s_Cameras.TryGetValue(camera, out entry);
        }

        /// <summary>The state of a camera that has rendered, Unknown otherwise.</summary>
        public static AgesShadowCameraState StateOf(Camera camera) => TryGet(camera, out var e) ? e.State : AgesShadowCameraState.Unknown;

        /// <summary>The cameras that have rendered with the feature (dead ones dropped).</summary>
        public static IEnumerable<KeyValuePair<Camera, Entry>> All()
        {
            s_Dead.Clear();
            foreach (var kv in s_Cameras)
                if (kv.Key == null) s_Dead.Add(kv.Key);
            foreach (var c in s_Dead) s_Cameras.Remove(c);
            return s_Cameras;
        }

        public static void Clear() => s_Cameras.Clear();
    }
}
