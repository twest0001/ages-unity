// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>
    /// Compiles a .agtg into a TextureGraphAsset main object, checks it with the library, and (when
    /// asked) bakes each output as a Texture2D sub-asset.
    /// </summary>
    [ScriptedImporter(1, TextureGraphDocument.AssetExtension)]
    internal sealed class TextureGraphImporter : ScriptedImporter
    {
        [Tooltip("Evaluate the graph when it is imported and keep each output as a texture inside the asset. Needs a graphics device.")]
        public bool bakeOutputs;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            // A rebuilt library may change node types and defaults: compile again.
            ctx.DependsOnSourceAsset(Application.platform == RuntimePlatform.WindowsEditor
                ? "Packages/com.twest.ages.texgraph/Plugins/Windows/x86_64/ages_texgraph.dll"
                : "Packages/com.twest.ages.texgraph/Plugins/Linux/x86_64/libages_texgraph.so");

            var graph = GraphDatabase.LoadGraphForImporter<TextureGraphDocument>(ctx.assetPath);
            if (graph == null)
            {
                ctx.LogImportError($"{ctx.assetPath}: not a texture graph");
                return;
            }

            ConvertResult converted;
            try { converted = GraphConverter.Convert(graph); }
            catch (Exception e)
            {
                ctx.LogImportError($"{ctx.assetPath}: could not compile: {e}");
                return;
            }

            bool ok = true;
            foreach (var d in converted.Diagnose())
            {
                if (d.error) { ctx.LogImportError($"{ctx.assetPath}: {d.message}"); ok = false; }
                else ctx.LogImportWarning($"{ctx.assetPath}: {d.message}");
            }

            var asset = converted.asset;
            converted.asset = null;
            asset.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
            try { TextureGraphEditorKernels.Collect(asset); }
            catch (Exception e) { ctx.LogImportWarning($"{ctx.assetPath}: kernels not collected: {e.Message}"); }
            ctx.AddObjectToAsset("graph", asset);
            ctx.SetMainObject(asset);

            if (!ok && bakeOutputs) ctx.LogImportWarning($"{ctx.assetPath}: not baked because the graph has errors.");
            if (ok && bakeOutputs) Bake(ctx, asset);
        }

        static void Bake(AssetImportContext ctx, TextureGraphAsset asset)
        {
            try
            {
                var baked = TextureGraphBake.Render(asset, out string problem);
                if (baked == null) { ctx.LogImportWarning($"{ctx.assetPath}: not baked: {problem}"); return; }
                if (baked.Count == 0) ctx.LogImportWarning($"{ctx.assetPath}: the graph made no textures to keep.");
                foreach (var b in baked)
                {
                    b.Texture.name = b.Name;
                    ctx.AddObjectToAsset("texture:" + b.Name, b.Texture);
                }
            }
            catch (Exception e) { ctx.LogImportWarning($"{ctx.assetPath}: not baked: {e.Message}"); }
        }
    }
}
