// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>Runs the library's diagnostics over every graph asset.</summary>
    public static unsafe class TextureGraphValidateAll
    {
        [MenuItem("Tools/AGES/Texture Graph/Validate All")]
        public static void Run()
        {
            int graphs = 0, problems = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(TextureGraphAsset)))
            {
                var asset = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (asset == null) continue;
                graphs++;
                foreach (var message in Diagnose(asset))
                {
                    problems++;
                    Debug.LogError($"{asset.name}: {message}", asset);
                }
            }
            Debug.Log($"Texture graph validation: {graphs} graph(s), {problems} problem(s).");
        }

        /// <summary>What is wrong with a graph; empty when it is valid.</summary>
        public static List<string> Diagnose(TextureGraphAsset asset)
        {
            var messages = new List<string>();
            foreach (var (uid, message) in DiagnoseEntries(asset))
                messages.Add(uid == 0 ? message : $"node {uid}: {message}");
            return messages;
        }

        /// <summary>The library's diagnostics as (node id, message); node id 0 is the whole graph.</summary>
        public static List<(ulong node, string message)> DiagnoseEntries(TextureGraphAsset asset)
        {
            const int Capacity = 64;
            var messages = new List<(ulong, string)>();
            var handle = TextureGraphSystem.Open();
            byte[] blob;
            try { blob = asset.Compile(TextureGraphCatalogue.Load()); }
            catch (System.Exception e)
            {
                messages.Add((0, e.Message));
                return messages;
            }
            var diagnostics = new AgesTgDiagnostic[Capacity];
            uint count = 0;
            fixed (byte* p = blob)
            fixed (AgesTgDiagnostic* d = diagnostics)
                TextureGraphSystem.Check(handle.Api.graph_diagnose(handle.Context,
                    new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }, d, Capacity, &count), "texgraph diagnose");
            for (int i = 0; i < count && i < Capacity; i++)
            {
                var entry = diagnostics[i];
                messages.Add((entry.node_uid, AgesCore.FromUtf8(entry.message, 104)));
            }
            return messages;
        }
    }
}
