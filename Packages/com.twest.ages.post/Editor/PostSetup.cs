// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Post.Rendering;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Post.Editor
{
    /// <summary>Adds the renderer feature to the active URP asset's renderers and creates a post volume.</summary>
    public static class PostSetup
    {
        static ScriptableRendererData[] Renderers()
        {
            var asset = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (asset == null) return new ScriptableRendererData[0];
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            return Enumerable.Range(0, list.arraySize)
                .Select(i => list.GetArrayElementAtIndex(i).objectReferenceValue as ScriptableRendererData)
                .Where(d => d != null).ToArray();
        }

        [MenuItem("Tools/AGES/Post/Add Renderer Feature")]
        public static void InstallFeature()
        {
            var renderers = Renderers();
            if (renderers.Length == 0)
            {
                Debug.LogWarning("[ages:post] The active render pipeline is not URP: set a URP asset in Project Settings > Graphics.");
                return;
            }
            foreach (var data in renderers) Install(data);
            AssetDatabase.SaveAssets();
        }

        static void Install(ScriptableRendererData data)
        {
            var existing = data.rendererFeatures.OfType<AgesPostRendererFeature>().FirstOrDefault();
            if (existing != null)
            {
                if (existing.isActive) return;
                Undo.RecordObject(existing, "Enable AGES Post feature");
                existing.SetActive(true);
                EditorUtility.SetDirty(existing);
                return;
            }
            var feature = ScriptableObject.CreateInstance<AgesPostRendererFeature>();
            feature.name = "AGES Post";
            feature.shaders.Assign();
            Undo.RegisterCreatedObjectUndo(feature, "Add AGES Post feature");
            Undo.RecordObject(data, "Add AGES Post feature");
            AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long localId);
            var serialized = new SerializedObject(data);
            var features = serialized.FindProperty("m_RendererFeatures");
            var map = serialized.FindProperty("m_RendererFeatureMap");
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            map.arraySize++;
            map.GetArrayElementAtIndex(map.arraySize - 1).longValue = localId;
            serialized.ApplyModifiedProperties();
            EditorUtility.SetDirty(data);
        }

        [MenuItem("GameObject/AGES/Post/Post Volume", false, 10)]
        public static void CreateVolume(MenuCommand command)
        {
            var go = new GameObject("AGES Post Volume");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            var volume = go.AddComponent<Volume>();
            volume.isGlobal = true;
            var path = EditorUtility.SaveFilePanelInProject("Post volume profile", "AgesPostProfile", "asset",
                "Where to save the volume profile");
            if (!string.IsNullOrEmpty(path))
            {
                var profile = ScriptableObject.CreateInstance<VolumeProfile>();
                AssetDatabase.CreateAsset(profile, path);
                var exposure = profile.Add<AgesAutoExposure>();
                exposure.enable.Override(true);
                AssetDatabase.AddObjectToAsset(exposure, profile);
                AssetDatabase.SaveAssets();
                volume.sharedProfile = profile;
            }
            Undo.RegisterCreatedObjectUndo(go, "Create AGES Post Volume");
            Selection.activeGameObject = go;
        }
    }
}
