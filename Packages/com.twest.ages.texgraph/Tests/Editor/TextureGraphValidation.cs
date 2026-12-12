// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Texgraph.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Tests
{
    /// <summary>
    /// Batch validator: -executeMethod Ages.Texgraph.Tests.TextureGraphValidation.Run (needs a graphics device).
    /// Checks that every kernel compiles, then evaluates a small graph and reads the pixels back.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class TextureGraphValidation
    {
        static int s_Failures;

        static void Check(bool ok, string what)
        {
            if (ok) return;
            s_Failures++;
            Debug.LogError("texgraph validation: " + what);
        }

        public static void Run()
        {
            RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(s_Failures == 0 ? 0 : 1);
        }

        /// <summary>The checks without the exit; returns the number of failures.</summary>
        public static int RunChecks()
        {
            s_Failures = 0;
            try
            {
                Check(SystemInfo.supportsComputeShaders, "no compute shader support (run with a graphics device)");
                var ops = TextureGraphCatalogue.Load();
                var kernels = new List<string> { "tg_import", "tg_upload" };
                foreach (var op in ops.Values)
                    if (op.Kernel.Length > 0) kernels.Add(op.Kernel);
                foreach (var name in kernels) CheckKernel(name);
                Evaluate(ops, "ages.tg.invert", new Color(0.25f, 0.5f, 0.75f, 1f), new Color(0.75f, 0.5f, 0.25f, 1f));
                Evaluate(ops, "ages.tg.grayscale", new Color(1f, 0f, 0f, 1f), new Color(0.2126f, 0.2126f, 0.2126f, 1f));
                CheckChecker(ops);
                CheckBlendModes(ops);
                CheckSliced(ops);
            }
            catch (Exception e)
            {
                s_Failures++;
                Debug.LogException(e);
            }
            Debug.Log(s_Failures == 0 ? "AGES-PASS texgraph" : $"AGES-FAIL texgraph: {s_Failures} failure(s)");
            return s_Failures;
        }

        // A compute error can pass silently: import again, read the messages and require the kernel to dispatch.
        static void CheckKernel(string name)
        {
            var shader = TextureGraphEditorKernels.Load(name);
            if (shader == null) { Check(false, "missing kernel " + name); return; }
            AssetDatabase.ImportAsset(AssetDatabase.GetAssetPath(shader), ImportAssetOptions.ForceSynchronousImport);
            foreach (var message in ShaderUtil.GetComputeShaderMessages(shader))
                Check(message.severity != UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error, $"{name}: {message.message}");
            Check(shader.HasKernel("CSMain"), name + " has no CSMain");
            if (shader.HasKernel("CSMain")) Check(shader.IsSupported(shader.FindKernel("CSMain")), name + " did not compile");
        }

        const int Size = 16;

        // constant -> op -> output, evaluated on the GPU.
        static void Evaluate(Dictionary<string, TextureGraphOp> ops, string op, Color input, Color expected)
        {
            var asset = NewGraph();
            asset.nodes.Add(Constant(1, input));
            asset.nodes.Add(Node(2, op, Edge("x", 1)));
            var pixels = Render(ops, asset, 2, int.MaxValue, out bool gray);
            if (pixels == null) return;
            Color c = pixels[3 + 3 * Size];
            float error = Mathf.Abs(c.r - expected.r) + (gray ? 0f : Mathf.Abs(c.g - expected.g) + Mathf.Abs(c.b - expected.b));
            Check(error < 0.01f, $"{op}: got {c}, expected {expected}");
        }

        // 2 x 2 tiles: the texels sit well inside a tile, so row order does not matter.
        static void CheckChecker(Dictionary<string, TextureGraphOp> ops)
        {
            var asset = NewGraph();
            asset.nodes.Add(Node(1, "ages.tg.checker", Value("tiles", new Vector4(2, 2, 0, 0))));
            var pixels = Render(ops, asset, 1, int.MaxValue, out _);
            if (pixels == null) return;
            Check(pixels[3 + 3 * Size].r < 0.01f, $"checker: first tile is {pixels[3 + 3 * Size]}, expected colour A (black)");
            Check(pixels[11 + 3 * Size].r > 0.99f, $"checker: next tile is {pixels[11 + 3 * Size]}, expected colour B (white)");
            Check(pixels[11 + 11 * Size].r < 0.01f, $"checker: diagonal tile is {pixels[11 + 11 * Size]}, expected colour A");
        }

        static void CheckBlendModes(Dictionary<string, TextureGraphOp> ops)
        {
            // Background 0.5, foreground 0.25. Keys are the values of the blend_mode enum.
            var expected = new Dictionary<int, float>
                { { 0, 0.25f }, { 1, 0.75f }, { 2, 0.25f }, { 3, 0.125f }, { 5, 0.625f }, { 11, 0.25f }, { 12, 0.5f }, { 13, 0.25f } };
            foreach (var pair in expected)
            {
                var asset = NewGraph();
                asset.nodes.Add(Constant(1, new Color(0.5f, 0.5f, 0.5f, 1f)));
                asset.nodes.Add(Constant(2, new Color(0.25f, 0.25f, 0.25f, 1f)));
                asset.nodes.Add(Node(3, "ages.tg.blend", Edge("background", 1), Edge("foreground", 2),
                                     Value("mode", new Vector4(pair.Key, 0, 0, 0))));
                var pixels = Render(ops, asset, 3, int.MaxValue, out _);
                if (pixels == null) continue;
                float got = pixels[3 + 3 * Size].r;
                Check(Mathf.Abs(got - pair.Value) < 0.01f, $"blend mode {pair.Key}: got {got}, expected {pair.Value}");
            }
        }

        // One pass per step must give the same texels as running the plan at once.
        static void CheckSliced(Dictionary<string, TextureGraphOp> ops)
        {
            var asset = NewGraph();
            asset.nodes.Add(Node(1, "ages.tg.checker"));
            asset.nodes.Add(Node(2, "ages.tg.invert", Edge("x", 1)));
            asset.nodes.Add(Node(3, "ages.tg.grayscale", Edge("x", 2)));
            var whole = Render(ops, asset, 3, int.MaxValue, out _, keep: true);
            var sliced = Render(ops, asset, 3, 1, out _);
            if (whole == null || sliced == null) return;
            int different = 0;
            for (int i = 0; i < whole.Length; i++)
                if (whole[i] != sliced[i]) different++;
            Check(different == 0, $"time slicing changed {different} texels");
        }

        static TextureGraphAsset NewGraph()
        {
            var asset = ScriptableObject.CreateInstance<TextureGraphAsset>();
            asset.log2Width = asset.log2Height = 4;
            return asset;
        }

        static TextureGraphNode Node(int id, string op, params TextureGraphPinSetting[] pins)
        {
            var node = new TextureGraphNode { id = id, op = op };
            node.pins.AddRange(pins);
            return node;
        }

        static TextureGraphNode Constant(int id, Color color) => Node(id, "ages.tg.constant", Value("color", color));

        static TextureGraphPinSetting Value(string key, Vector4 value) => new TextureGraphPinSetting { key = key, value = value };

        static TextureGraphPinSetting Edge(string key, int source) =>
            new TextureGraphPinSetting { key = key, bind = TextureGraphBind.Node, source = source };

        /// <summary>Evaluates `node` of the graph. Null (and a failure) when nothing came out.</summary>
        static unsafe Color[] Render(Dictionary<string, TextureGraphOp> ops, TextureGraphAsset asset, int node,
                                     int passesPerStep, out bool gray, bool keep = false)
        {
            asset.outputs.Clear();
            asset.outputs.Add(new TextureGraphOutput { name = "Out", node = node, sRGB = false });
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            const ulong GraphId = 0x7E57UL;
            var blob = asset.Compile(ops);
            fixed (byte* p = blob)
                TextureGraphSystem.Check(api.graph_register(handle.Context, GraphId,
                    new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }), "graph_register");
            var desc = new AgesTgInstanceDesc
            {
                size = (uint)sizeof(AgesTgInstanceDesc), version = AgesTexgraphH.AGES_TG_INSTANCE_DESC_VERSION, graph_id = GraphId,
            };
            AgesTgInstance instance;
            TextureGraphSystem.Check(api.instance_create(handle.Context, &desc, &instance), "instance_create");
            Color[] pixels = null;
            bool single = false;
            var executor = TextureGraphExecutor.Shared;
            Check(executor.Begin(instance, results =>
            {
                foreach (var r in results)
                {
                    var read = new Texture2D(r.Texture.width, r.Texture.height, TextureFormat.RGBAFloat, false, true);
                    RenderTexture.active = r.Texture;
                    read.ReadPixels(new Rect(0, 0, read.width, read.height), 0, 0);
                    RenderTexture.active = null;
                    pixels = read.GetPixels();
                    // A single-channel result reads back as red only.
                    single = r.Texture.graphicsFormat == TextureGraphExecutor.Format(AgesTexgraphH.AGES_TG_FORMAT_R16F)
                             || r.Texture.graphicsFormat == TextureGraphExecutor.Format(AgesTexgraphH.AGES_TG_FORMAT_R8);
                    UnityEngine.Object.DestroyImmediate(read);
                    r.Texture.Release();
                    UnityEngine.Object.DestroyImmediate(r.Texture);
                }
            }, force: true), "plan_begin refused");
            while (!executor.Step(passesPerStep)) { }
            Check(pixels != null, "no output from node " + node);
            gray = single;
            api.instance_destroy(handle.Context, instance);
            api.graph_unregister(handle.Context, GraphId);
            if (!keep) UnityEngine.Object.DestroyImmediate(asset);
            return pixels;
        }
    }
}
