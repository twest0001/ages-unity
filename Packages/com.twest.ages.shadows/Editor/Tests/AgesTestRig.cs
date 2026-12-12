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
    /// <summary>
    /// The project's render pipeline settings: the Graphics default and the pipeline of every
    /// quality level. A test that swaps in a throwaway pipeline restores all of them, and saves
    /// the settings again, so the project never keeps a reference to a deleted test asset (which
    /// Unity writes as an empty pipeline, leaving the project without URP).
    /// </summary>
    public sealed class AgesPipelineSnapshot
    {
        const string QualityPath = "ProjectSettings/QualitySettings.asset";
        // Paths as well as objects: building an asset bundle reloads the project's pipeline
        // assets, so a held reference can die (and a dead reference compares equal to none).
        readonly RenderPipelineAsset _default;
        readonly RenderPipelineAsset[] _levels;
        readonly string _defaultPath;
        readonly string[] _paths;
        readonly int _current;

        public AgesPipelineSnapshot()
        {
            _default = GraphicsSettings.defaultRenderPipeline;
            _current = QualitySettings.GetQualityLevel();
            _defaultPath = Key(_default);
            _levels = new RenderPipelineAsset[QualitySettings.count];
            _paths = new string[_levels.Length];
            for (int i = 0; i < _levels.Length; i++)
            {
                _levels[i] = QualitySettings.GetRenderPipelineAssetAt(i);
                _paths[i] = Key(_levels[i]);
            }
        }

        // The asset's path, its name when it has none (a test asset), or "none".
        static string Key(RenderPipelineAsset a)
        {
            if (a == null) return "none";
            string path = AssetDatabase.GetAssetPath(a);
            return string.IsNullOrEmpty(path) ? a.name : path;
        }

        // The held object, or the asset loaded again from its path when the object was reloaded.
        static RenderPipelineAsset Live(RenderPipelineAsset held, string key)
        {
            if (held != null) return held;
            return key != "none" && key.Contains("/") ? AssetDatabase.LoadAssetAtPath<RenderPipelineAsset>(key) : null;
        }

        static UnityEngine.Object QualityObject()
        {
            var all = AssetDatabase.LoadAllAssetsAtPath(QualityPath);
            return all != null && all.Length > 0 ? all[0] : null;
        }

        /// <summary>Puts every pipeline back and saves the settings files.</summary>
        public void Restore()
        {
            if (QualitySettings.GetQualityLevel() != _current) QualitySettings.SetQualityLevel(_current, false);
            var quality = QualityObject();
            if (quality != null)
            {
                var so = new SerializedObject(quality);
                var list = so.FindProperty("m_QualitySettings");
                for (int i = 0; list != null && i < Math.Min(list.arraySize, _levels.Length); i++)
                {
                    var p = list.GetArrayElementAtIndex(i).FindPropertyRelative("customRenderPipeline");
                    if (p != null) p.objectReferenceValue = Live(_levels[i], _paths[i]);
                }
                so.ApplyModifiedPropertiesWithoutUndo();
            }
            QualitySettings.renderPipeline = _current < _levels.Length ? Live(_levels[_current], _paths[_current]) : null;
            GraphicsSettings.defaultRenderPipeline = Live(_default, _defaultPath);
            // Setting a value back does not mark the settings changed, yet Unity may have written
            // them to disk while the test asset was set (a build or asset save does): write them again.
            if (quality != null) EditorUtility.SetDirty(quality);
            var graphics = GraphicsSettings.GetGraphicsSettings();
            if (graphics != null) EditorUtility.SetDirty(graphics);
            AssetDatabase.SaveAssets();
        }

        /// <summary>What differs from the snapshot now, or null when everything matches.</summary>
        public string Differences()
        {
            var diff = new List<string>();
            if (Key(GraphicsSettings.defaultRenderPipeline) != _defaultPath)
                diff.Add($"Graphics default {Key(GraphicsSettings.defaultRenderPipeline)} (was {_defaultPath})");
            if (QualitySettings.count != _levels.Length) diff.Add($"{QualitySettings.count} quality levels (was {_levels.Length})");
            for (int i = 0; i < Math.Min(QualitySettings.count, _levels.Length); i++)
            {
                string now = Key(QualitySettings.GetRenderPipelineAssetAt(i));
                if (now != _paths[i]) diff.Add($"level {QualitySettings.names[i]} {now} (was {_paths[i]})");
            }
            if (QualitySettings.GetQualityLevel() != _current) diff.Add($"current level {QualitySettings.GetQualityLevel()} (was {_current})");
            return diff.Count == 0 ? null : string.Join("; ", diff);
        }

    }

    public sealed class AgesTestPipeline : IDisposable
    {
        public readonly UniversalRendererData Renderer;
        public readonly UniversalRenderPipelineAsset Asset;
        readonly AgesPipelineSnapshot _old;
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

            _old = new AgesPipelineSnapshot();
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
            // Back to the project's pipelines before the test asset is destroyed, so none points at it.
            _old.Restore();
            AgesShadowsSetup.PipelineOverride = null;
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
