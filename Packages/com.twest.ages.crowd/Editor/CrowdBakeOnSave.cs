// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Crowd.EditorTools
{
    /// <summary>
    /// Bakes a lane graph builder when the scene is saved and its lanes changed since the last bake, so nobody has to
    /// press Bake. Builders with Bake On Save off, and builders whose lanes are not valid yet, are left alone.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class CrowdBakeOnSave
    {
        [InitializeOnLoadMethod]
        static void Hook() => EditorSceneManager.sceneSaving += (scene, path) =>
        {
            foreach (var root in scene.GetRootGameObjects())
                foreach (var builder in root.GetComponentsInChildren<LaneGraphBuilder>(true))
                    BakeIfStale(builder);
        };

        /// <summary>Bakes the builder (creating its output asset when missing). Returns true when it baked.</summary>
        public static bool BakeIfStale(LaneGraphBuilder builder)
        {
            if (builder == null || !builder.bakeOnSave || !builder.IsStale) return false;
            try
            {
                var blob = builder.Cook();
                if (builder.output == null) CreateOutput(builder);
                builder.output.SetBlob(blob);
                EditorUtility.SetDirty(builder);
                AssetDatabase.SaveAssetIfDirty(builder.output);
                return true;
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[ages:crowd] '{builder.name}' was not baked on save: {e.Message}", builder);
                return false;
            }
        }

        public static void CreateOutput(LaneGraphBuilder builder)
        {
            var asset = ScriptableObject.CreateInstance<LaneGraphAsset>();
            AgesPaths.Create(asset, AgesPaths.ForObject(builder, "Crowd"), builder.name + " Lane Graph");
            Undo.RecordObject(builder, "Assign lane graph");
            builder.output = asset;
        }
    }
}
