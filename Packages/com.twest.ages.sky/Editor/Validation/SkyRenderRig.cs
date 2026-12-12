// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky.Components;
using Ages.Sky.Rendering;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// A new empty scene rendered through a temporary copy of the project's URP
    /// asset with the sky feature added. Nothing in the project changes.
    /// </summary>
    public sealed class SkyRenderRig : IDisposable
    {
        readonly UniversalRenderPipelineAsset _asset;
        readonly UniversalRendererData _renderer;
        readonly AgesSkyRendererFeature _feature;
        readonly RenderPipelineAsset _oldDefault, _oldQuality;
        public readonly Material Ground, Box;
        /// <summary>The temporary pipeline asset the rig renders with.</summary>
        public UniversalRenderPipelineAsset Asset => _asset;

        public SkyRenderRig()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("the project has no URP asset");
            _oldDefault = GraphicsSettings.defaultRenderPipeline;
            _oldQuality = QualitySettings.renderPipeline;

            var list = new SerializedObject(current).FindProperty("m_RendererDataList");
            var source = (UniversalRendererData)list.GetArrayElementAtIndex(0).objectReferenceValue;
            _renderer = UnityEngine.Object.Instantiate(source);
            _renderer.rendererFeatures.Clear();
            _feature = ScriptableObject.CreateInstance<AgesSkyRendererFeature>();
            _feature.name = "AGES Sky";
            _feature.shaders.Assign();
            _feature.Create();
            if (!_feature.shaders.IsComplete) throw new InvalidOperationException("the sky shaders did not import");
            _renderer.rendererFeatures.Add(_feature);
            _renderer.SetDirty();

            _asset = UnityEngine.Object.Instantiate(current);
            var serialized = new SerializedObject(_asset);
            var renderers = serialized.FindProperty("m_RendererDataList");
            renderers.arraySize = 1;
            renderers.GetArrayElementAtIndex(0).objectReferenceValue = _renderer;
            serialized.FindProperty("m_DefaultRendererIndex").intValue = 0;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            _asset.supportsHDR = true;
            _asset.shadowDistance = 500f;
            // Not saved, and not unloaded as unused when the recorder enters Play mode
            // (an unloaded asset leaves Unity on the built-in renderer: no sky pass,
            // magenta URP materials).
            _asset.hideFlags = _renderer.hideFlags = _feature.hideFlags = HideFlags.DontSave;
            GraphicsSettings.defaultRenderPipeline = _asset;
            QualitySettings.renderPipeline = _asset;

            Ground = Lit(new Color(0.22f, 0.2f, 0.17f), 0.05f);
            Box = Lit(new Color(0.75f, 0.74f, 0.72f), 0.2f);
        }

        static Material Lit(Color color, float smoothness)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { hideFlags = HideFlags.HideAndDontSave };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        /// <summary>URP distances for a scene with <paramref name="unitsPerMetre"/> units to the metre.</summary>
        public void SetScale(float unitsPerMetre) => _asset.shadowDistance = 500f * unitsPerMetre;

        public SkyDemoScene BuildDemo(float scale = 1f) => SkyDemoScene.Build(Ground, Box, scale);

        /// <summary>One frame of the camera at a fixed time, into <paramref name="target"/>.</summary>
        public static void Render(SkyDemoScene demo, RenderTexture target, double time)
        {
            demo.environment.TimeOverride = time;
            demo.environment.Tick();
            var request = new RenderPipeline.StandardRequest { destination = target };
            if (!RenderPipeline.SupportsRenderRequest(demo.camera, request))
                throw new InvalidOperationException("the pipeline does not accept render requests");
            RenderPipeline.SubmitRenderRequest(demo.camera, request);
            // The ambient probe and reflection of this frame light the next one.
            AsyncGPUReadback.WaitAllRequests();
        }

        public static RenderTexture HdrTarget(int width, int height)
        {
            var t = new RenderTexture(width, height, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear)
            {
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        public static Color[] Read(RenderTexture target)
        {
            var request = AsyncGPUReadback.Request(target, 0, TextureFormat.RGBAFloat);
            request.WaitForCompletion();
            if (request.hasError) throw new InvalidOperationException("GPU readback failed for " + target.name);
            return request.GetData<Color>().ToArray();
        }

        /// <summary>Renders <paramref name="frames"/> frames (histories settle) and reads the last.</summary>
        public static Color[] Capture(SkyDemoScene demo, int width, int height, int frames = 8)
        {
            var target = HdrTarget(width, height);
            try
            {
                for (int i = 0; i < frames; i++) Render(demo, target, 1.0 + i / 30.0);
                return Read(target);
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        public void Dispose()
        {
            if (AgesSkyEnvironment.Active != null) AgesSkyEnvironment.Active.Release();
            GraphicsSettings.defaultRenderPipeline = _oldDefault;
            QualitySettings.renderPipeline = _oldQuality;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            _feature.Dispose();
            UnityEngine.Object.DestroyImmediate(_feature);
            UnityEngine.Object.DestroyImmediate(_renderer);
            UnityEngine.Object.DestroyImmediate(_asset);
            UnityEngine.Object.DestroyImmediate(Ground);
            UnityEngine.Object.DestroyImmediate(Box);
        }
    }
}
