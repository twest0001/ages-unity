// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch-mode test support: a throwaway Forward+ URP pipeline, camera rendering
// into a texture and pixel readback.
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Editor.Tests
{
    public sealed class AgesTestPipeline : IDisposable
    {
        public readonly UniversalRendererData Renderer;
        public readonly UniversalRenderPipelineAsset Asset;
        readonly RenderPipelineAsset _oldDefault, _oldQuality;
        readonly bool _oldAsync;

        public AgesTestPipeline(params ScriptableRendererFeature[] features) : this(RenderingMode.ForwardPlus, features) { }

        public AgesTestPipeline(RenderingMode mode, params ScriptableRendererFeature[] features)
        {
            Renderer = ScriptableObject.CreateInstance<UniversalRendererData>();
            Renderer.name = "AgesShadowsTestRenderer";
            Renderer.renderingMode = mode;
            Renderer.postProcessData = null;
            foreach (var f in features) Add(f);
            Asset = UniversalRenderPipelineAsset.Create(Renderer);
            Asset.name = "AgesShadowsTestURP";
            // Survives the scene changes of a test (loading a scene unloads unreferenced assets).
            Renderer.hideFlags = Asset.hideFlags = HideFlags.HideAndDontSave;
            AgesShadowsSetup.SetRenderingLayers(Asset, true); // lets the light's shadow layers starve URP's cascades
            Asset.msaaSampleCount = 1;
            Asset.shadowDistance = 100;

            _oldDefault = GraphicsSettings.defaultRenderPipeline;
            _oldQuality = QualitySettings.renderPipeline;
            GraphicsSettings.defaultRenderPipeline = Asset;
            QualitySettings.renderPipeline = Asset;
            AgesShadowsSetup.PipelineOverride = Asset; // the setup sees only the test asset, not the project's quality levels
            _oldAsync = ShaderUtil.allowAsyncCompilation;
            ShaderUtil.allowAsyncCompilation = false;
        }

        public void Add(ScriptableRendererFeature f)
        {
            f.Create();
            Renderer.rendererFeatures.Add(f);
            Renderer.SetDirty();
        }

        public void Dispose()
        {
            GraphicsSettings.defaultRenderPipeline = _oldDefault;
            AgesShadowsSetup.PipelineOverride = null;
            QualitySettings.renderPipeline = _oldQuality;
            ShaderUtil.allowAsyncCompilation = _oldAsync;
            UnityEngine.Object.DestroyImmediate(Asset);
            UnityEngine.Object.DestroyImmediate(Renderer);
        }
    }

    public static class AgesTestRender
    {
        /// <summary>Renders one frame of <paramref name="camera"/> into <paramref name="target"/>.</summary>
        public static void Frame(Camera camera, RenderTexture target) =>
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = target });

        public static Texture2D Read(RenderTexture source)
        {
            var old = RenderTexture.active;
            RenderTexture.active = source;
            var tex = new Texture2D(source.width, source.height, TextureFormat.RGBA32, false);
            tex.ReadPixels(new Rect(0, 0, source.width, source.height), 0, 0);
            tex.Apply();
            RenderTexture.active = old;
            return tex;
        }

        public static void SavePng(Texture2D tex, string name)
        {
            System.IO.Directory.CreateDirectory("Library/AgesVsm");
            System.IO.File.WriteAllBytes($"Library/AgesVsm/{name}.png", tex.EncodeToPNG());
        }
    }

    /// <summary>AGES-PASS / AGES-FAIL / AGES-SKIP lines and the exit code.</summary>
    public sealed class AgesReport
    {
        public int Failures;
        public readonly List<string> Lines = new List<string>();

        void Log(string line, LogType type = LogType.Log)
        {
            Lines.Add(line);
            Debug.unityLogger.Log(type, (object)line);
        }

        public bool Check(string item, bool ok, string detail = "")
        {
            if (ok) Log($"AGES-PASS {item}{(detail.Length > 0 ? " (" + detail + ")" : "")}");
            else { Failures++; Log($"AGES-FAIL {item}: {detail}"); }
            return ok;
        }

        public void Skip(string item, string why) => Log($"AGES-SKIP {item}: {why}");
    }
}
