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
        static void Hook()
        {
            EditorSceneManager.sceneSaving += (scene, path) =>
            {
                if (!AgesBackground.Enabled) return; // Project Settings > AGES > Build now bakes them instead
                BakeScene(scene);
            };
            AgesBackground.RegisterBuilder("Crowd lane graphs", () =>
            {
                int n = 0;
                for (int i = 0; i < EditorSceneManager.sceneCount; i++) n += BakeScene(EditorSceneManager.GetSceneAt(i));
                return n;
            });
        }

        /// <summary>Bakes every stale builder of a scene in one asset-editing batch. Returns how many baked.</summary>
        public static int BakeScene(UnityEngine.SceneManagement.Scene scene)
        {
            if (!scene.IsValid() || !scene.isLoaded) return 0;
            int baked = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (var root in scene.GetRootGameObjects())
                    foreach (var builder in root.GetComponentsInChildren<LaneGraphBuilder>(true))
                        if (BakeIfStale(builder)) baked++;
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return baked;
        }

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
