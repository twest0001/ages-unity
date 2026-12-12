// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.ScreenSpace.Editor
{
    /// <summary>
    /// A small test scene built in code, with its own URP asset (4096 shadow map,
    /// four cascades, high soft shadows, SMAA). Nothing is saved; Dispose restores
    /// the project's pipeline settings.
    /// </summary>
    internal sealed class AgesScreenSpaceDemoScene : IDisposable
    {
        public const int Width = 1920, Height = 1080;

        public Camera camera;
        public Light sun;
        public AgesScreenSpaceVolume volume;
        public AgesScreenSpaceRendererFeature feature;
        public Transform mover;

        readonly RenderPipelineAsset _oldDefault, _oldQuality;
        readonly UniversalRenderPipelineAsset _asset;
        readonly RenderTexture _target;
        readonly Texture2D _image;
        readonly List<UnityEngine.Object> _owned = new List<UnityEngine.Object>();

        T Own<T>(T o) where T : UnityEngine.Object
        {
            o.hideFlags = HideFlags.HideAndDontSave;
            _owned.Add(o);
            return o;
        }

        public AgesScreenSpaceDemoScene()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var current = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (current == null) throw new InvalidOperationException("the project has no URP asset");
            _oldDefault = GraphicsSettings.defaultRenderPipeline;
            _oldQuality = QualitySettings.renderPipeline;

            var source = (UniversalRendererData)new SerializedObject(current).FindProperty("m_RendererDataList")
                .GetArrayElementAtIndex(0).objectReferenceValue;
            var renderer = Own(UnityEngine.Object.Instantiate(source));
            renderer.rendererFeatures.Clear();
            feature = Own(ScriptableObject.CreateInstance<AgesScreenSpaceRendererFeature>());
            feature.name = "AGES Screen Space";
            feature.AssignShaders();
            feature.Create();
            if (!feature.IsComplete) throw new InvalidOperationException("the sslight shaders did not import");
            renderer.rendererFeatures.Add(feature);

            _asset = Own(UnityEngine.Object.Instantiate(current));
            var serialized = new SerializedObject(_asset);
            var renderers = serialized.FindProperty("m_RendererDataList");
            renderers.arraySize = 1;
            renderers.GetArrayElementAtIndex(0).objectReferenceValue = renderer;
            serialized.FindProperty("m_DefaultRendererIndex").intValue = 0;
            serialized.FindProperty("m_SoftShadowsSupported").boolValue = true;
            serialized.FindProperty("m_SoftShadowQuality").intValue = 3; // high
            serialized.ApplyModifiedPropertiesWithoutUndo();
            _asset.supportsHDR = true;
            _asset.msaaSampleCount = 1;
            _asset.renderScale = 1f;
            _asset.mainLightShadowmapResolution = 4096;
            _asset.shadowCascadeCount = 4;
            _asset.shadowDistance = 20f;
            GraphicsSettings.defaultRenderPipeline = _asset;
            QualitySettings.renderPipeline = _asset;

            Build();

            _target = Own(new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB));
            camera.targetTexture = _target;
            // Made after NewScene, which unloads unowned objects.
            _image = Own(new Texture2D(Width, Height, TextureFormat.RGB24, false));
        }

        Material Lit(Color color, float smoothness, float metallic = 0f)
        {
            var m = Own(new Material(Shader.Find("Universal Render Pipeline/Lit")));
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            m.SetFloat("_Metallic", metallic);
            return m;
        }

        Transform Shape(PrimitiveType type, Vector3 position, Vector3 scale, Material material, Vector3 euler = default)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.SetPositionAndRotation(position, Quaternion.Euler(euler));
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go.transform;
        }

        void Build()
        {
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.42f, 0.46f, 0.54f);

            var sunObject = new GameObject("Sun");
            sun = sunObject.AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.95f, 0.86f);
            sun.intensity = 1.25f;
            sun.shadows = LightShadows.Soft;
            sunObject.AddComponent<AgesContactShadowLight>();
            RenderSettings.sun = sun;
            SetSun(42f, -35f);

            camera = new GameObject("Camera").AddComponent<Camera>();
            camera.enabled = false;
            camera.fieldOfView = 40f;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 60f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.12f, 0.15f, 0.2f);
            var data = camera.GetUniversalAdditionalCameraData();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;

            var profile = Own(ScriptableObject.CreateInstance<VolumeProfile>());
            profile.Add<Tonemapping>(true).mode.Override(TonemappingMode.Neutral);
            volume = profile.Add<AgesScreenSpaceVolume>(true);
            volume.aoIntensity.value = 0.9f;
            volume.aoRadius.value = 0.8f;
            volume.aoPower.value = 2f;
            volume.reflectionIntensity.value = 1f;
            volume.shadowContrast.value = 4f;
            var volumeObject = new GameObject("Volume").AddComponent<Volume>();
            volumeObject.sharedProfile = profile;

            // Polished floor (reflections), with a matte mat in front for the small things.
            Shape(PrimitiveType.Cube, new Vector3(0f, -0.1f, 0f), new Vector3(16f, 0.2f, 12f), Lit(new Color(0.07f, 0.075f, 0.085f), 0.93f));
            var plaster = Lit(new Color(0.78f, 0.76f, 0.72f), 0.1f);
            Shape(PrimitiveType.Cube, new Vector3(0f, 0.006f, -1.35f), new Vector3(2.4f, 0.012f, 1.3f), plaster);

            // Corner with stacked blocks on the left (ambient occlusion).
            Shape(PrimitiveType.Cube, new Vector3(-2.4f, 0.006f, 0.9f), new Vector3(2f, 0.012f, 1.8f), plaster);
            Shape(PrimitiveType.Cube, new Vector3(-2.4f, 0.8f, 1.85f), new Vector3(2f, 1.6f, 0.15f), plaster);
            Shape(PrimitiveType.Cube, new Vector3(-3.45f, 0.8f, 0.95f), new Vector3(0.15f, 1.6f, 1.95f), plaster);
            Shape(PrimitiveType.Cube, new Vector3(-3.05f, 0.262f, 1.45f), new Vector3(0.5f, 0.5f, 0.5f), plaster);
            Shape(PrimitiveType.Cube, new Vector3(-2.5f, 0.187f, 1.52f), new Vector3(0.35f, 0.35f, 0.35f), plaster, new Vector3(0f, 18f, 0f));
            Shape(PrimitiveType.Cube, new Vector3(-3.07f, 0.65f, 1.47f), new Vector3(0.28f, 0.28f, 0.28f), plaster, new Vector3(0f, 31f, 0f));
            Shape(PrimitiveType.Sphere, new Vector3(-2.75f, 0.212f, 0.95f), Vector3.one * 0.4f, plaster);
            Shape(PrimitiveType.Cylinder, new Vector3(-1.9f, 0.31f, 1.4f), new Vector3(0.3f, 0.3f, 0.3f), plaster);

            // Gravel and thin pegs on the mat (contact shadows).
            var random = new System.Random(7);
            float R(float a, float b) => a + (float)random.NextDouble() * (b - a);
            var stone = Lit(new Color(0.55f, 0.43f, 0.3f), 0.15f);
            for (int i = 0; i < 260; i++)
            {
                float s = R(0.018f, 0.05f);
                Shape(PrimitiveType.Sphere, new Vector3(R(-1.1f, 0.35f), 0.012f + s * 0.3f, R(-1.9f, -0.8f)),
                      new Vector3(s, s * 0.7f, s), stone, new Vector3(0f, R(0f, 360f), 0f));
            }
            var wood = Lit(new Color(0.3f, 0.16f, 0.07f), 0.2f);
            for (int i = 0; i < 14; i++)
                Shape(PrimitiveType.Cylinder, new Vector3(0.52f + 0.11f * (i % 5), 0.09f, -1.7f + 0.2f * (i / 5)),
                      new Vector3(0.016f, 0.08f, 0.016f), wood, new Vector3(R(-8f, 8f), 0f, R(-8f, 8f)));

            // Bright shapes standing on the polished floor (reflections).
            Shape(PrimitiveType.Cube, new Vector3(-0.85f, 0.45f, 1.0f), new Vector3(0.35f, 0.9f, 0.35f), Lit(new Color(0.85f, 0.12f, 0.08f), 0.5f), new Vector3(0f, 25f, 0f));
            Shape(PrimitiveType.Cylinder, new Vector3(0.0f, 0.55f, 1.5f), new Vector3(0.3f, 0.55f, 0.3f), Lit(new Color(0.1f, 0.65f, 0.2f), 0.5f));
            Shape(PrimitiveType.Sphere, new Vector3(0.7f, 0.3f, 0.75f), Vector3.one * 0.6f, Lit(new Color(0.95f, 0.75f, 0.25f), 0.75f, 1f));
            mover = Shape(PrimitiveType.Cube, new Vector3(0f, 0.2f, 0.35f), Vector3.one * 0.3f, Lit(new Color(0.1f, 0.3f, 0.9f), 0.5f));
            Shape(PrimitiveType.Cube, new Vector3(0f, 1.0f, 2.5f), new Vector3(3.2f, 2f, 0.15f), Lit(new Color(0.5f, 0.52f, 0.58f), 0.1f));

            // Two skin-like heads: the left one scatters, the right one is the same colour on stock Lit.
            Shape(PrimitiveType.Cube, new Vector3(2.55f, 0.2f, 0.6f), new Vector3(1.5f, 0.4f, 0.6f), plaster);
            var skin = new Color(0.82f, 0.56f, 0.45f);
            var scattering = Own(new Material(Shader.Find("AGES/Subsurface Lit")));
            scattering.SetColor("_BaseColor", skin);
            scattering.SetFloat("_Smoothness", 0.4f);
            var skinProfile = Own(ScriptableObject.CreateInstance<AgesSubsurfaceProfile>());
            foreach (var (x, material) in new[] { (2.2f, scattering), (2.9f, Lit(skin, 0.4f)) })
            {
                var head = new GameObject("Head").transform;
                head.position = new Vector3(x, 0.72f, 0.6f);
                void Part(PrimitiveType type, Vector3 at, Vector3 scale, Vector3 euler = default)
                {
                    var part = Shape(type, head.position + at, scale, material, euler);
                    if (material != scattering) return;
                    var sss = part.gameObject.AddComponent<AgesSubsurface>();
                    sss.profile = skinProfile;
                    sss.Apply();
                }
                Part(PrimitiveType.Sphere, Vector3.zero, new Vector3(0.52f, 0.64f, 0.52f));
                Part(PrimitiveType.Capsule, new Vector3(0f, -0.01f, -0.26f), new Vector3(0.07f, 0.09f, 0.1f), new Vector3(-18f, 0f, 0f));
                Part(PrimitiveType.Sphere, new Vector3(-0.27f, 0f, 0f), new Vector3(0.05f, 0.14f, 0.1f));
                Part(PrimitiveType.Sphere, new Vector3(0.27f, 0f, 0f), new Vector3(0.05f, 0.14f, 0.1f));
                Part(PrimitiveType.Capsule, new Vector3(0f, -0.13f, -0.23f), new Vector3(0.045f, 0.09f, 0.045f), new Vector3(0f, 0f, 90f));
                Part(PrimitiveType.Capsule, new Vector3(0f, 0.09f, -0.24f), new Vector3(0.05f, 0.17f, 0.05f), new Vector3(0f, 0f, 90f));
            }
        }

        public void SetSun(float pitch, float yaw) => sun.transform.rotation = Quaternion.Euler(pitch, yaw, 0f);

        public void Effects(bool ao, bool contact, bool reflections, bool subsurface)
        {
            volume.ambientOcclusion.value = ao;
            volume.contactShadows.value = contact;
            volume.reflections.value = reflections;
            volume.subsurface.value = subsurface;
        }

        public void Look(Vector3 from, Vector3 at)
        {
            camera.transform.position = from;
            camera.transform.rotation = Quaternion.LookRotation(at - from);
        }

        /// <summary>One frame; the result stays valid until the next call.</summary>
        public Texture2D Render()
        {
            camera.Render();
            var active = RenderTexture.active;
            RenderTexture.active = _target;
            _image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0, false);
            _image.Apply(false);
            RenderTexture.active = active;
            return _image;
        }

        public void Dispose()
        {
            GraphicsSettings.defaultRenderPipeline = _oldDefault;
            QualitySettings.renderPipeline = _oldQuality;
            camera.targetTexture = null;
            _target.Release();
            feature.Dispose();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            foreach (var o in _owned)
                if (o != null) UnityEngine.Object.DestroyImmediate(o);
        }
    }
}
