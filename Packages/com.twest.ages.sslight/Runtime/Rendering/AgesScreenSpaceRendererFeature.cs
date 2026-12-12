// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.ScreenSpace
{
    /// <summary>
    /// Screen-space ambient occlusion, contact shadows, reflections and subsurface
    /// scattering for URP (compute-capable platforms). Settings come from the
    /// AGES/Screen Space Lighting volume override.
    /// </summary>
    [UnityEngine.Icon("Packages/com.twest.ages.sslight/Editor/Icons/AgesSslightAsset.png")]
    public sealed class AgesScreenSpaceRendererFeature : ScriptableRendererFeature
    {
        public ComputeShader hzb, ao, shadows, reflections, reflectionTemporal, subsurface;
        public Shader surface, shadowResolve;

        AgesScreenSpaceRenderer _renderer;
        AgesScreenSpacePrePass _pre;
        AgesScreenSpacePostPass _post;

        public bool IsComplete => hzb && ao && shadows && reflections && reflectionTemporal && subsurface && surface && shadowResolve;

        /// <summary>The state of one camera, for validators and debug views.</summary>
        public AgesScreenSpaceView View(Camera camera) => _renderer?.Find(camera);

#if UNITY_EDITOR
        /// <summary>Fills the shader references from the package.</summary>
        public void AssignShaders()
        {
            const string root = "Packages/com.twest.ages.sslight/Shaders/";
            ComputeShader C(string n) => UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(root + n);
            hzb = C("EpicDerived/AgesSslightHZB.compute");
            ao = C("EpicDerived/AgesSslightAO.compute");
            shadows = C("EpicDerived/AgesSslightShadows.compute");
            reflections = C("EpicDerived/AgesSslightReflections.compute");
            reflectionTemporal = C("AgesSslightSsrTemporal.compute");
            subsurface = C("EpicDerived/AgesSslightSubsurface.compute");
            surface = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>(root + "Unity/AgesSslightSurface.shader");
            shadowResolve = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>(root + "Unity/AgesSslightShadowResolve.shader");
        }

        void Reset() => AssignShaders();
#endif

        public override void Create()
        {
            _renderer?.Dispose();
            _renderer = null;
            if (!IsComplete) return;
            _renderer = new AgesScreenSpaceRenderer(this);
            _pre = new AgesScreenSpacePrePass(_renderer) { renderPassEvent = RenderPassEvent.AfterRenderingPrePasses + 1 };
            _post = new AgesScreenSpacePostPass(_renderer) { renderPassEvent = RenderPassEvent.BeforeRenderingTransparents };
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var type = renderingData.cameraData.cameraType;
            if (_renderer == null
                || (type != CameraType.Game && type != CameraType.SceneView)) return;
            var volume = VolumeManager.instance.stack.GetComponent<AgesScreenSpaceVolume>();
            if (volume == null || !(volume.ambientOcclusion.value || volume.contactShadows.value
                                    || volume.reflections.value || volume.subsurface.value)) return;
            if (!AgesGraphics.CanRun("Screen Space Lighting") || !AgesScreenSpaceSystem.TryOpen()) return;
            renderer.EnqueuePass(_pre);
            renderer.EnqueuePass(_post);
        }

        protected override void Dispose(bool disposing)
        {
            _renderer?.Dispose();
            _renderer = null;
        }
    }
}
