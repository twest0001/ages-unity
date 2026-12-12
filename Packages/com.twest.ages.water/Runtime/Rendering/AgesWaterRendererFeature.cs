// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Water
{
    /// <summary>Draws the scene's AGES water in URP (RenderGraph): the surface, and the view from underneath.</summary>
    [DisallowMultipleRendererFeature("AGES Water")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesWaterRendererFeature : ScriptableRendererFeature
    {
        [Tooltip("Shader that draws the water surface.")] public Shader surfaceShader;
        [Tooltip("Shader that tints the view when the camera is under water.")] public Shader underwaterShader;

        AgesWaterSurfacePass m_Surface;
        AgesWaterUnderwaterPass m_Underwater;
        Material m_SurfaceMaterial, m_UnderwaterMaterial;

        public override void Create()
        {
#if UNITY_EDITOR
            if (AssignShaders()) UnityEditor.EditorUtility.SetDirty(this);
#endif
            DisposeMaterials();
            if (surfaceShader != null) m_SurfaceMaterial = CoreUtils.CreateEngineMaterial(surfaceShader);
            if (underwaterShader != null) m_UnderwaterMaterial = CoreUtils.CreateEngineMaterial(underwaterShader);
            m_Surface = m_SurfaceMaterial != null ? new AgesWaterSurfacePass(m_SurfaceMaterial) : null;
            m_Underwater = m_UnderwaterMaterial != null ? new AgesWaterUnderwaterPass(m_UnderwaterMaterial) : null;
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var camera = renderingData.cameraData.camera;
            var surface = AgesWaterSurface.Active;
            if (m_Surface == null || surface == null || !surface.isActiveAndEnabled || camera.cameraType == CameraType.Preview ||
                camera.cameraType == CameraType.Reflection || !AgesGraphics.CanRun("Water"))
                return;
            if (!surface.Prepare(camera, out var frame)) return;
            m_Surface.Setup(surface, frame, camera);
            renderer.EnqueuePass(m_Surface);
            if (m_Underwater != null && m_Underwater.Setup(surface, camera)) renderer.EnqueuePass(m_Underwater);
        }

        protected override void Dispose(bool disposing) => DisposeMaterials();

        void DisposeMaterials()
        {
            CoreUtils.Destroy(m_SurfaceMaterial);
            CoreUtils.Destroy(m_UnderwaterMaterial);
            m_SurfaceMaterial = m_UnderwaterMaterial = null;
        }

#if UNITY_EDITOR
        bool AssignShaders()
        {
            bool changed = false;
            if (surfaceShader == null)
            {
                surfaceShader = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>("Packages/com.twest.ages.water/Shaders/Unity/AgesWaterSurface.shader");
                changed |= surfaceShader != null;
            }
            if (underwaterShader == null)
            {
                underwaterShader = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>("Packages/com.twest.ages.water/Shaders/Unity/AgesWaterUnderwater.shader");
                changed |= underwaterShader != null;
            }
            return changed;
        }
#endif
    }
}
