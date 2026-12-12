// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Post.Editor;
using Ages.Post.Rendering;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Post.Tests
{
    /// <summary>Renders real cameras through URP with the post feature on, and fails on any draw that lacks a buffer.</summary>
    public class PostPipelineTests
    {
        const int Width = 256, Height = 192;

        readonly List<Object> _objects = new List<Object>();
        RenderPipelineAsset _oldDefault, _oldQuality;
        AgesDepthOfField _dof;
        Camera _camera;
        RenderTexture _target;

        T Own<T>(T o) where T : Object { _objects.Add(o); return o; }

        [SetUp]
        public void SetUp()
        {
            AgesPostGpuChecks.OpenLibrary();
            _oldDefault = GraphicsSettings.defaultRenderPipeline;
            _oldQuality = QualitySettings.renderPipeline;
        }

        [TearDown]
        public void TearDown()
        {
            GraphicsSettings.defaultRenderPipeline = _oldDefault;
            QualitySettings.renderPipeline = _oldQuality;
            RenderTexture.active = null;
            foreach (var o in _objects) if (o != null) Object.DestroyImmediate(o);
            _objects.Clear();
        }

        // A URP asset built in memory, so nothing is written to the project.
        void Build(PostQualityPreset preset)
        {
            var data = Own(ScriptableObject.CreateInstance<UniversalRendererData>());
            var feature = Own(ScriptableObject.CreateInstance<AgesPostRendererFeature>());
            feature.name = "AGES Post";
            feature.shaders.Assign();
            var quality = Own(ScriptableObject.CreateInstance<AgesPostQualityAsset>());
            quality.preset = preset;
            feature.quality = quality;
            data.rendererFeatures.Add(feature);
            var asset = Own(UniversalRenderPipelineAsset.Create(data));
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

            Solid(PrimitiveType.Cube, new Vector3(0f, -1f, 10f), new Vector3(30f, 0.2f, 40f), new Color(0.5f, 0.5f, 0.5f));
            Solid(PrimitiveType.Cube, new Vector3(-0.4f, 0f, 1.2f), Vector3.one * 0.3f, new Color(0.9f, 0.2f, 0.1f));
            Solid(PrimitiveType.Sphere, new Vector3(0.8f, 0.5f, 14f), Vector3.one * 0.6f, new Color(40f, 36f, 28f));
            var light = Own(new GameObject("Sun")).AddComponent<Light>();
            light.type = LightType.Directional;
            light.transform.rotation = Quaternion.Euler(50f, 30f, 0f);

            _camera = Own(new GameObject("Camera")).AddComponent<Camera>();
            _camera.fieldOfView = 60f;
            _camera.allowHDR = true;
            _camera.clearFlags = CameraClearFlags.SolidColor;
            _camera.backgroundColor = new Color(0.2f, 0.3f, 0.5f);
            _camera.GetUniversalAdditionalCameraData().renderPostProcessing = true;
            _target = Own(new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGBHalf));
            _camera.targetTexture = _target;

            var profile = Own(ScriptableObject.CreateInstance<VolumeProfile>());
            _dof = profile.Add<AgesDepthOfField>(true);
            _dof.focalDistance.value = 1.2f;
            _dof.aperture.value = 1.2f;
            var volume = Own(new GameObject("Volume")).AddComponent<Volume>();
            volume.isGlobal = true;
            volume.sharedProfile = profile;
        }

        void Solid(PrimitiveType type, Vector3 position, Vector3 scale, Color color)
        {
            var go = Own(GameObject.CreatePrimitive(type));
            go.transform.position = position;
            go.transform.localScale = scale;
            var material = Own(new Material(Shader.Find("Universal Render Pipeline/Unlit")));
            material.SetColor("_BaseColor", color);
            go.GetComponent<Renderer>().sharedMaterial = material;
        }

        // Renders twice (the second frame reuses what the first built) and returns the image.
        Color[] Render(CameraType type, AgesPostGpuChecks.UnboundBufferWatch watch)
        {
            _camera.cameraType = type;
            Color[] image = null;
            for (int frame = 0; frame < 2; frame++)
            {
                _camera.Render();
                var texture = Own(new Texture2D(Width, Height, TextureFormat.RGBAFloat, false));
                RenderTexture.active = _target;
                texture.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);   // waits for the GPU, so the driver's warnings are in by now
                RenderTexture.active = null;
                image = texture.GetPixels();
            }
            Assert.IsNull(watch.Problem, type + ": " + watch.Problem);
            return image;
        }

        static float Difference(Color[] a, Color[] b)
        {
            double sum = 0;
            for (int i = 0; i < a.Length; i++) sum += Mathf.Abs(a[i].r - b[i].r) + Mathf.Abs(a[i].g - b[i].g) + Mathf.Abs(a[i].b - b[i].b);
            return (float)(sum / a.Length);
        }

        [Test]
        public void DepthOfFieldOffDrawsNoSprites()
        {
            Build(PostQualityPreset.Desktop);
            using var watch = new AgesPostGpuChecks.UnboundBufferWatch();
            _dof.enable.value = false;
            Render(CameraType.Game, watch);
        }

        [Test]
        public void DepthOfFieldWithScatterBindsItsList()
        {
            Build(PostQualityPreset.Desktop);
            using var watch = new AgesPostGpuChecks.UnboundBufferWatch();
            _dof.enable.value = false;
            var off = Render(CameraType.Game, watch);
            _dof.enable.value = true;
            var on = Render(CameraType.Game, watch);
            Assert.Greater(Difference(off, on), 0.002f, "depth of field did not change the image, so the pass did not run");
        }

        [Test]
        public void DepthOfFieldWithoutScatterBindsItsList()
        {
            Build(PostQualityPreset.LowEnd);
            using var watch = new AgesPostGpuChecks.UnboundBufferWatch();
            _dof.enable.value = true;
            Render(CameraType.Game, watch);
        }

        [Test]
        public void PreviewReflectionAndSceneCamerasStayQuiet()
        {
            Build(PostQualityPreset.Desktop);
            using var watch = new AgesPostGpuChecks.UnboundBufferWatch();
            _dof.enable.value = true;
            foreach (var type in new[] { CameraType.Preview, CameraType.Reflection, CameraType.SceneView, CameraType.Game })
                Render(type, watch);
        }
    }
}
