// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Sky.Components;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky
{
    /// <summary>Ticks the active sky once before the cameras of a frame are culled.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the subscription outlives Play sessions
    static class SkyRuntime
    {
        static bool s_Hooked;

        public static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            RenderPipelineManager.beginContextRendering += OnBeginContext;
        }

        static void OnBeginContext(ScriptableRenderContext context, List<Camera> cameras)
        {
            // Before culling, so the lights are lit with this frame's colour.
            var env = AgesSkyEnvironment.Active;
            if (env != null) env.Tick();
        }
    }
}
