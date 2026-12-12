// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Deform.Editor
{
    /// <summary>
    /// Cooks a deformer graph when it is imported or saved, so nobody has to run Cook Graph after each edit. A graph
    /// whose cook already matches its data is left alone, and one that failed is not retried until it changes.
    /// Turn it off per graph with Cook On Import.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class DeformCookOnImport : AssetPostprocessor
    {
        /// <summary>Cooks wait until imports stop, run a few milliseconds per editor update, and show progress.</summary>
        public static readonly AgesWorkQueue Queue = new AgesWorkQueue("Cook deformer graphs");
        static readonly Dictionary<string, string> s_Failed = new Dictionary<string, string>();

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            foreach (string path in imported)
            {
                if (!path.EndsWith(".asset") || path.Contains("/Generated/")) continue;
                if (AssetDatabase.GetMainAssetTypeAtPath(path) == typeof(DeformGraphAsset)) { string graphPath = path; Queue.Add(graphPath, () => CookIfNeeded(AssetDatabase.LoadAssetAtPath<DeformGraphAsset>(graphPath))); }
            }
        }

        [InitializeOnLoadMethod]
        static void RegisterBuilder() => AgesBackground.RegisterBuilder("Deformer graphs", () =>
        {
            int n = 0;
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(DeformGraphAsset)))
                if (CookIfNeeded(AssetDatabase.LoadAssetAtPath<DeformGraphAsset>(AssetDatabase.GUIDToAssetPath(guid)))) n++;
            return n;
        });

        /// <summary>Cooks the graph when it asks for it and its cook is missing or old. Returns true when it cooked.</summary>
        public static bool CookIfNeeded(DeformGraphAsset graph)
        {
            if (graph == null || !graph.cookOnImport || !DeformCooker.IsStale(graph)) return false;
            string path = AssetDatabase.GetAssetPath(graph);
            string hash = DeformCooker.SourceHash(graph);
            if (s_Failed.TryGetValue(path, out var failed) && failed == hash) return false;
            DeformerProgramAsset program = null;
            try { program = DeformCooker.Cook(graph); }
            catch (System.Exception e) { Debug.LogWarning($"[ages:deform] {graph.name}: not cooked yet ({e.Message})", graph); }
            if (program == null) { s_Failed[path] = hash; return false; }
            s_Failed.Remove(path);
            return true;
        }
    }
}
