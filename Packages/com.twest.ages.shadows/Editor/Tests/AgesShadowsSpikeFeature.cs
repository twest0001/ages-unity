// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Spike C0: only the screen-shadow injection, with a test pattern instead of a
// projection, to check that URP samples it and draws nothing into its cascades.
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Editor.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed class AgesShadowsSpikeFeature : ScriptableRendererFeature
    {
        public static int Recorded;

        sealed class Pattern : ScriptableRenderPass
        {
            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                var camera = frame.Get<UniversalCameraData>();
                var texture = AgesScreenShadow.CreateTexture(rg, camera);
                AgesScreenShadow.RecordTestPattern(rg, texture, camera);
                AgesScreenShadow.RecordBind(rg, texture);
                Recorded++;
            }
        }

        sealed class Restore : ScriptableRenderPass
        {
            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame) =>
                AgesScreenShadow.RecordRestore(rg, frame.Get<UniversalShadowData>());
        }

        Pattern _pattern;
        Restore _restore;

        public override void Create()
        {
            _pattern = new Pattern { renderPassEvent = RenderPassEvent.AfterRenderingPrePasses + 1 };
            _restore = new Restore { renderPassEvent = RenderPassEvent.BeforeRenderingTransparents };
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            _pattern.ConfigureInput(ScriptableRenderPassInput.Depth);
            renderer.EnqueuePass(_pattern);
            renderer.EnqueuePass(_restore);
        }
    }
}
