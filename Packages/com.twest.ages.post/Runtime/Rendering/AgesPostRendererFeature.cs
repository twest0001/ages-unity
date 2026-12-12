// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Post.Rendering
{
    /// <summary>Runs the AGES post effects before URP's post processing (RenderGraph).</summary>
    [DisallowMultipleRendererFeature("AGES Post")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesPostRendererFeature : ScriptableRendererFeature
    {
        /// <summary>When above zero, the seconds every frame advances exposure adaptation by. For offline renders, where the wall clock is not the frame time.</summary>
        public static float DeltaTimeOverride;

        public AgesPostQualityAsset quality;
        public PostShaderSet shaders = new PostShaderSet();

        AgesPostRenderPass _pass;

        public override void Create()
        {
#if UNITY_EDITOR
            if (shaders.Assign()) UnityEditor.EditorUtility.SetDirty(this);
#endif
            PostSettingsBuilder.DefaultKernel = shaders.defaultBloomKernel;
            AgesPostCompute.BindStandIns();
            _pass?.Dispose();
            _pass = shaders.IsComplete ? new AgesPostRenderPass(shaders) : null;
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (_pass == null) return;
            AgesPostCompute.BindStandIns();
            if (!renderingData.cameraData.postProcessEnabled) return;
            var type = renderingData.cameraData.camera.cameraType;
            if (type != CameraType.Game && type != CameraType.SceneView) return;
            if (!AgesGraphics.CanRun("Post Processing")) return;
            _pass.quality = quality;
            // Depth of field reads the depth buffer; ask for it only when it is on.
            var dof = VolumeManager.instance.stack.GetComponent<AgesDepthOfField>();
            _pass.ConfigureInput(dof != null && dof.IsActive() ? ScriptableRenderPassInput.Depth : ScriptableRenderPassInput.None);
            renderer.EnqueuePass(_pass);
        }

        protected override void Dispose(bool disposing)
        {
            _pass?.Dispose();
            _pass = null;
        }
    }
}
