// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Destruct;
using Ages.Physics;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.Destruction
{
    /// <summary>
    /// The recorded destruction showcase: a ball against an anchored brick wall, a two-level
    /// block dropped from height, and a blast field behind a radially fractured pane. Writes
    /// one PNG per frame into $AGES_VIDEO_DIR, checks what happened and quits the editor.
    /// </summary>
    [DefaultExecutionOrder(1000)]
    public sealed class DestructShowcase : MonoBehaviour
    {
        public const int Fps = 30;
        public const float Seconds = 22, BallTime = 2, BlockTime = 7, BlastTime = 12.5f;

        public Camera view;
        public Light sun;
        public AgesDestructible wall, block, pane;
        public GameObject ball;
        public AgesDestructionField blast;

        const int Width = 1920, Height = 1080;
        RenderTexture _target;
        Texture2D _picture;
        string _folder;
        int _frame, _errors;
        readonly Dictionary<string, int> _breaks = new Dictionary<string, int>();
        int _removals;
        bool _anchored, _blasted;
        RenderPipelineAsset _previous;

        void Start()
        {
            Application.logMessageReceived += Log;
            _folder = Environment.GetEnvironmentVariable("AGES_VIDEO_DIR");
            Directory.CreateDirectory(_folder);
            Quality();
            Time.captureFramerate = Fps;
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            _picture = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            view.enabled = false;
            Watch(wall, "wall");
            Watch(block, "block");
            Watch(pane, "pane");
        }

        void Watch(AgesDestructible d, string name)
        {
            _breaks[name] = 0;
            d.onEvent += e =>
            {
                if (e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_BREAK) _breaks[name]++;
                if (e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_REMOVAL_BEGIN) _removals++;
            };
        }

        void Log(string message, string stack, LogType type)
        {
            // The editor's own search indexer can throw on a fresh Library.
            if (stack.Contains("UnityEditor.Search")) return;
            if (type == LogType.Error || type == LogType.Exception) _errors++;
        }

        // Holds the bottom row of the wall and the rim of the pane with anchor fields.
        void Anchor()
        {
            var world = wall.World;
            Box(world, new Vector3(wall.transform.position.x, 0.12f, 0), new Vector3(3, 0.14f, 1));
            var c = pane.transform.position;
            Box(world, new Vector3(c.x, 0.12f, c.z), new Vector3(1.6f, 0.3f, 0.5f));
            Box(world, new Vector3(c.x - 1.25f, c.y, c.z), new Vector3(0.35f, 1.4f, 0.5f));
            Box(world, new Vector3(c.x + 1.25f, c.y, c.z), new Vector3(0.35f, 1.4f, 0.5f));
        }

        static void Box(AgesDestructionWorld world, Vector3 centre, Vector3 half) =>
            world.ApplyField(AgesDestructH.AGES_DESTRUCT_TARGET_ANCHOR, new[]
            {
                new AgesDestructFieldNode
                {
                    type = AgesDestructH.AGES_DESTRUCT_FIELD_BOX_FALLOFF,
                    child_a = -1, child_b = -1,
                    position = new AgesVec3 { x = centre.x, y = centre.y, z = centre.z },
                    vector = new AgesVec3 { x = half.x, y = half.y, z = half.z },
                    rotation = new AgesQuat { w = 1 },
                    magnitude = 1, min_range = 0, max_range = 1,
                },
            });

        void LateUpdate()
        {
            if (_folder == null) return;
            float t = _frame / (float)Fps;
            if (!_anchored) { Anchor(); _anchored = true; }
            if (t >= BallTime && !ball.activeSelf) ball.SetActive(true);
            if (t >= BlockTime && !block.gameObject.activeSelf) block.gameObject.SetActive(true);
            if (t >= BlastTime && !_blasted) { blast.Fire(); _blasted = true; }
            // Frame 0 only warms up: pieces appear in LateUpdate of the destructibles.
            var request = new RenderPipeline.StandardRequest { destination = _target };
            RenderPipeline.SubmitRenderRequest(view, request);
            var previous = RenderTexture.active;
            RenderTexture.active = _target;
            _picture.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = previous;
            File.WriteAllBytes(Path.Combine(_folder, $"frame_{_frame:D5}.png"), _picture.EncodeToPNG());
            if (++_frame >= Mathf.RoundToInt(Seconds * Fps)) Finish();
        }

        void Finish()
        {
            _folder = null;
            Check(ball.transform.position.y > 0, $"the ball stayed above the floor ({ball.transform.position.y:F2} m)");
            Check(_breaks["wall"] > 0, $"wall broke ({_breaks["wall"]} break events)");
            Check(wall.IsBroken && block.IsBroken && pane.IsBroken, "all three exhibits broke");
            Check(_breaks["block"] > 1, $"block broke over several levels ({_breaks["block"]} break events)");
            Check(_breaks["pane"] > 0, $"pane broke from the field ({_breaks["pane"]} break events)");
            Check(_removals > 0, $"debris removal started ({_removals} bodies)");
            int errors = _errors;
            Check(errors == 0, $"no errors logged in Play mode ({errors})");
            Application.logMessageReceived -= Log;
            QualitySettings.renderPipeline = _previous;
            EditorApplication.Exit(_errors == 0 ? 0 : 1);
        }

        void Check(bool ok, string what)
        {
            if (ok) Debug.Log($"AGES-PASS destruct showcase: {what}");
            else Debug.LogError($"AGES-FAIL destruct showcase: {what}");
        }

        // 4096 four-cascade high soft shadows and SMAA, on copies of the URP asset and renderer.
        void Quality()
        {
            _previous = QualitySettings.renderPipeline;
            var asset = Object.Instantiate(GraphicsSettings.currentRenderPipeline);
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            var renderer = Object.Instantiate(list.GetArrayElementAtIndex(0).objectReferenceValue);
            var post = AssetDatabase.LoadMainAssetAtPath("Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            Set(renderer, "postProcessData", p => p.objectReferenceValue = post);
            Set(asset, "m_RendererDataList.Array.data[0]", p => p.objectReferenceValue = renderer);
            Set(asset, "m_MainLightShadowsSupported", p => p.boolValue = true);
            Set(asset, "m_MainLightShadowmapResolution", p => p.intValue = 4096);
            Set(asset, "m_ShadowCascadeCount", p => p.intValue = 4);
            Set(asset, "m_ShadowDistance", p => p.floatValue = 30);
            Set(asset, "m_SoftShadowsSupported", p => p.boolValue = true);
            Set(asset, "m_SoftShadowQuality", p => p.intValue = 3);
            QualitySettings.renderPipeline = (RenderPipelineAsset)asset;
            ShaderUtil.allowAsyncCompilation = false;
            Set(Urp(sun.gameObject, "UniversalAdditionalLightData"), "m_SoftShadowQuality", p => p.intValue = 3);
            var data = Urp(view.gameObject, "UniversalAdditionalCameraData");
            Set(data, "m_RenderPostProcessing", p => p.boolValue = true);
            Set(data, "m_Antialiasing", p => p.intValue = 2);        // SMAA
            Set(data, "m_AntialiasingQuality", p => p.intValue = 2); // High
        }

        static Component Urp(GameObject on, string type)
        {
            var t = Type.GetType($"UnityEngine.Rendering.Universal.{type}, Unity.RenderPipelines.Universal.Runtime", true);
            return on.TryGetComponent(t, out var found) ? found : on.AddComponent(t);
        }

        static void Set(Object target, string path, Action<SerializedProperty> write)
        {
            var serialized = new SerializedObject(target);
            var property = serialized.FindProperty(path);
            write(property);
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }
    }
}
#endif
