// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>In the editor, kernels come straight from the package folder.</summary>
    [InitializeOnLoad]
    public static class TextureGraphEditorKernels
    {
        public const string Folder = "Packages/com.twest.ages.texgraph/Shaders/Unity/";

        static TextureGraphEditorKernels() => TextureGraphExecutor.ResolveKernel = Load;

        public static ComputeShader Load(string name) => AssetDatabase.LoadAssetAtPath<ComputeShader>(Folder + name + ".compute");

        /// <summary>Stores on the asset the kernels a player build needs.</summary>
        public static void Collect(TextureGraphAsset asset)
        {
            var ops = TextureGraphCatalogue.Load();
            var names = new HashSet<string> { "tg_import", "tg_upload" };
            foreach (var node in asset.nodes)
                if (ops.TryGetValue(node.op, out var op) && op.Kernel.Length > 0) names.Add(op.Kernel);
            var kernels = new List<ComputeShader>();
            foreach (var name in names)
            {
                var shader = Load(name);
                if (shader != null) kernels.Add(shader);
            }
            asset.kernels = kernels.ToArray();
            EditorUtility.SetDirty(asset);
        }
    }
}
