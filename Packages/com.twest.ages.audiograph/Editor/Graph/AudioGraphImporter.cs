// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>Compiles a .agesaudiograph into its AgesAudioGraph main asset.</summary>
    [ScriptedImporter(1, AudioGraphAsset.AssetExtension)]
    internal sealed class AudioGraphImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext ctx)
        {
            var asset = ScriptableObject.CreateInstance<AgesAudioGraph>();
            ctx.AddObjectToAsset("graph", asset);
            ctx.SetMainObject(asset);

            // A rebuilt library may change op versions and defaults: compile again.
            ctx.DependsOnSourceAsset(Application.platform == RuntimePlatform.WindowsEditor
                ? "Packages/com.twest.ages.audiograph/Plugins/Windows/x86_64/ages_audiograph.dll"
                : "Packages/com.twest.ages.audiograph/Plugins/Linux/x86_64/libages_audiograph.so");

            var graph = GraphDatabase.LoadGraphForImporter<AudioGraphAsset>(ctx.assetPath);
            if (graph == null)
            {
                ctx.LogImportError($"{ctx.assetPath}: not an audio graph");
                return;
            }

            CompileResult result;
            try
            {
                var catalog = OpCatalog.Current;
                var converted = GraphConverter.Convert(graph, catalog);
                result = GraphCompiler.Compile(converted.document, catalog);
                result.diagnostics.InsertRange(0, converted.diagnostics);
                foreach (var path in converted.subgraphs)
                    if (path != ctx.assetPath) ctx.DependsOnSourceAsset(path);
            }
            catch (Exception e)
            {
                ctx.LogImportError($"{ctx.assetPath}: could not compile: {e}");
                return;
            }

            foreach (var d in result.diagnostics)
                if (d.Severity == DiagnosticSeverity.Error) ctx.LogImportError($"{ctx.assetPath}: {d}");
                else ctx.LogImportWarning($"{ctx.assetPath}: {d}");
            if (!result.Ok) return;

            foreach (var buffer in result.buffers)
            {
                string path = AssetDatabase.GetAssetPath(buffer);
                if (!string.IsNullOrEmpty(path)) ctx.DependsOnSourceAsset(path);
            }
            asset.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
            result.Apply(asset,
                AgesAudioGraph.StableId("graph:" + AssetDatabase.AssetPathToGUID(ctx.assetPath)));
        }
    }
}
