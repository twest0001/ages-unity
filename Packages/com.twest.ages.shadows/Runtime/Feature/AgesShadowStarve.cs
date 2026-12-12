// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// While a camera shadowed by virtual shadow maps renders, the VSM lights' shadow
// rendering layers are an unused layer, so URP's cascade pass draws nothing (its
// keywords are replaced by ours anyway). The light is restored right after, so
// scenes are never changed and preview and reflection cameras keep URP shadows.
// Needs "Use Rendering Layers" on the URP asset; without it URP only draws the
// cascades for nothing.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Shadows
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesShadowStarve
    {
        /// <summary>A rendering layer no renderer is on (they default to the first one).</summary>
        public const int Layer = unchecked((int)0x80000000);

        static readonly HashSet<Camera> s_Cameras = new HashSet<Camera>();
        static readonly List<(Light light, int mask)> s_Saved = new List<(Light, int)>();
        static bool s_Hooked;

        public static void Hook()
        {
            if (s_Hooked) return;
            RenderPipelineManager.beginCameraRendering += Begin;
            RenderPipelineManager.endCameraRendering += End;
            s_Hooked = true;
        }

        public static void Unhook()
        {
            if (!s_Hooked) return;
            RenderPipelineManager.beginCameraRendering -= Begin;
            RenderPipelineManager.endCameraRendering -= End;
            s_Hooked = false;
            s_Cameras.Clear();
        }

        /// <summary>Called by the feature for a camera whose shadows it replaces (or no longer does).</summary>
        public static void Set(Camera camera, bool replaced)
        {
            if (replaced) s_Cameras.Add(camera);
            else s_Cameras.Remove(camera);
        }

        static void Begin(ScriptableRenderContext context, Camera camera)
        {
            if (!s_Cameras.Contains(camera)) return;
            foreach (var l in AgesShadowLight.All)
            {
                if (l == null || !l.Casts || l.IsLocal) continue; // URP Lit still needs URP's local shadows
                var light = l.Light;
                if (light.renderingLayerMask == Layer) continue;
                s_Saved.Add((light, light.renderingLayerMask));
                light.renderingLayerMask = Layer;
            }
        }

        static void End(ScriptableRenderContext context, Camera camera)
        {
            foreach (var (light, mask) in s_Saved)
                if (light != null) light.renderingLayerMask = mask;
            s_Saved.Clear();
        }
    }
}
