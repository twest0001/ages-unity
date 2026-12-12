// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RendererUtils;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Vt.Rendering
{
    /// <summary>
    /// Virtual texturing in URP (RenderGraph): the update and page rendering before
    /// the frame, then a small feedback pass whose pixels say which pages the camera
    /// needs.
    /// </summary>
    [DisallowMultipleRendererFeature("AGES Virtual Texturing")]
    [UnityEngine.Icon("Packages/com.twest.ages.vt/Editor/Icons/AgesVtAsset.png")]
    public sealed class AgesVtRendererFeature : ScriptableRendererFeature
    {
        [Tooltip("Feedback target size as a fraction of the screen.")]
        [Range(4, 32)] public int feedbackFactor = 8;
        public Shader pageTableShader;
        [Tooltip("Per-frame budgets. Empty: the library's defaults.")]
        public AgesVirtualTextureQuality quality;

        AgesVtPagePass _pages;
        AgesVtFeedbackPass _feedback;
        GraphicsBuffer _inactive;

        public override void Create()
        {
            if (pageTableShader == null) pageTableShader = Shader.Find("Hidden/AGES/Virtual Texture/Page Table");
            _pages?.Dispose();
            _feedback?.Dispose();
            _pages = pageTableShader != null ? new AgesVtPagePass(pageTableShader) { renderPassEvent = RenderPassEvent.BeforeRenderingPrePasses } : null;
            _feedback = new AgesVtFeedbackPass { renderPassEvent = RenderPassEvent.AfterRenderingOpaques };
            if (_inactive == null)
            {
                int stride = UnsafeUtility.SizeOf<AgesVtGpuTexture>();
                _inactive = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)AgesVtH.AGES_VT_MAX_TEXTURES, stride);
                _inactive.SetData(new byte[(int)AgesVtH.AGES_VT_MAX_TEXTURES * stride]);
            }
            AgesVtWorld.InactiveConstants = _inactive;
            AgesVtWorld.BindInactive();   // an update binds the real ones again
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var camera = renderingData.cameraData.camera;
            bool game = camera.cameraType == CameraType.Game;
            if (_pages == null || !AgesVtWorld.HasVolumes || (!game && camera.cameraType != CameraType.SceneView) ||
                !AgesGraphics.CanRun("Virtual Textures"))
                return;
            // One update per frame. Constants are relative to this camera; the other
            // cameras of the frame read the same ones (positions stay world space
            // relative to that origin).
            AgesVtWorld.Quality = quality;
            AgesVtWorld.Update(camera.transform.position);
            if (AgesVtWorld.Pending) renderer.EnqueuePass(_pages);
            // The game camera drives paging; in edit mode the scene view does.
            if (game == Application.isPlaying && SystemInfo.supportsAsyncGPUReadback)
            {
                _feedback.factor = feedbackFactor;
                renderer.EnqueuePass(_feedback);
            }
        }

        protected override void Dispose(bool disposing)
        {
            _pages?.Dispose();
            _feedback?.Dispose();
            _pages = null;
            _feedback = null;
            if (AgesVtWorld.InactiveConstants == _inactive) AgesVtWorld.InactiveConstants = null;
            _inactive?.Dispose();
            _inactive = null;
        }
    }
}
