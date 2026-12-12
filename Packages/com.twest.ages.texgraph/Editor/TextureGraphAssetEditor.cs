// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>The asset's inspector: its fields, a check and a bake to PNG.</summary>
    [CustomEditor(typeof(TextureGraphAsset))]
    public sealed class TextureGraphAssetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var status = new HelpBox("", HelpBoxMessageType.Info);
            status.style.display = DisplayStyle.None;
            var asset = (TextureGraphAsset)target;
            body.Add(new Button(() => TextureGraphBake.Bake(asset, message =>
            {
                status.text = message;
                status.style.display = DisplayStyle.Flex;
            })) { text = "Bake outputs to PNG" });
            body.Add(status);
        }

        protected override IEnumerable<AgesIssue> Validate(UnityEngine.Object item)
        {
            foreach (var message in TextureGraphValidateAll.Diagnose((TextureGraphAsset)item))
                yield return AgesIssue.Error(message, item);
        }
    }

    /// <summary>Evaluates a graph once and writes each output next to the asset.</summary>
    public static unsafe class TextureGraphBake
    {
        public static void Bake(TextureGraphAsset asset, System.Action<string> report)
        {
            string path = AssetDatabase.GetAssetPath(asset);
            if (string.IsNullOrEmpty(path)) { report("Save the asset first."); return; }
            ulong graphId = 0;
            AgesTgInstance instance = default;
            try
            {
                TextureGraphEditorKernels.Collect(asset);
                var handle = TextureGraphSystem.Open();
                ref var api = ref handle.Api;
                var executor = TextureGraphExecutor.Shared;
                var images = new Dictionary<ulong, Texture>();
                var blob = asset.Compile(TextureGraphCatalogue.Load(), images, executor.Materials);
                foreach (var pair in images)
                {
                    executor.Images[pair.Key] = pair.Value;
                    var desc = new AgesTgImageDesc
                    {
                        size = (uint)sizeof(AgesTgImageDesc), version = AgesTexgraphH.AGES_TG_IMAGE_DESC_VERSION,
                        width = (uint)pair.Value.width, height = (uint)pair.Value.height,
                        format = AgesTexgraphH.AGES_TG_FORMAT_RGBA8, content_version = pair.Value.updateCount,
                    };
                    TextureGraphSystem.Check(api.image_register(handle.Context, pair.Key, &desc), "texgraph image_register");
                }
                graphId = unchecked((ulong)(uint)asset.GetHashCode()) | (1UL << 63);
                fixed (byte* p = blob)
                    TextureGraphSystem.Check(api.graph_register(handle.Context, graphId,
                        new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }), "texgraph graph_register");
                var instanceDesc = new AgesTgInstanceDesc
                {
                    size = (uint)sizeof(AgesTgInstanceDesc), version = AgesTexgraphH.AGES_TG_INSTANCE_DESC_VERSION, graph_id = graphId,
                };
                TextureGraphSystem.Check(api.instance_create(handle.Context, &instanceDesc, &instance), "texgraph instance_create");
                int written = 0;
                if (!executor.Begin(instance, results =>
                {
                    foreach (var r in results)
                    {
                        if (r.OutputIndex >= 0 && r.OutputIndex < asset.outputs.Count)
                        {
                            Write(r, asset.outputs[r.OutputIndex].name, path);
                            written++;
                        }
                        r.Texture.Release();
                        Object.DestroyImmediate(r.Texture);
                    }
                }, force: true))
                {
                    report("Another texture graph is being evaluated. Try again.");
                    return;
                }
                executor.Step();
                AssetDatabase.Refresh();
                report($"Wrote {written} texture(s).");
            }
            catch (System.Exception e)
            {
                report(e.Message);
                Debug.LogException(e);
            }
            finally
            {
                var handle = TextureGraphSystem.Handle;
                if (handle.IsAttached)
                {
                    if (instance.id != 0) handle.Api.instance_destroy(handle.Context, instance);
                    if (graphId != 0) handle.Api.graph_unregister(handle.Context, graphId);
                }
            }
        }

        static void Write(in TextureGraphResult result, string name, string assetPath)
        {
            var rt = result.Texture;
            bool srgb = (result.Flags & AgesTexgraphH.AGES_TG_OUTPUT_SRGB) != 0;
            var read = new Texture2D(rt.width, rt.height, TextureFormat.RGBAFloat, false, true);
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            read.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            read.Apply(false);
            RenderTexture.active = previous;
            var pixels = read.GetPixels();
            if (srgb)
                for (int i = 0; i < pixels.Length; i++) pixels[i] = pixels[i].gamma;
            var png = new Texture2D(rt.width, rt.height, TextureFormat.RGBA32, false, true);
            png.SetPixels(pixels);
            var file = $"{Path.GetDirectoryName(assetPath)}/{Path.GetFileNameWithoutExtension(assetPath)}_{name}.png";
            File.WriteAllBytes(file, png.EncodeToPNG());
            Object.DestroyImmediate(read);
            Object.DestroyImmediate(png);
        }
    }
}
