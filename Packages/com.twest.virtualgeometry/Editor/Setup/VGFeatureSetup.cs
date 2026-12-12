// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace VirtualGeometry.EditorTools
{
    /// <summary>Adds the Virtual Geometry renderer feature to the active URP renderer.</summary>
    public static class VGFeatureSetup
    {
        /// <summary>The renderer data of the active URP asset's default renderer, or null (no URP asset).</summary>
        public static ScriptableRendererData ActiveRenderer() => AgesFixes.DefaultRendererData() as ScriptableRendererData;

        public static VirtualGeometryRendererFeature FeatureOf(ScriptableRendererData data) =>
            data == null ? null : data.rendererFeatures.OfType<VirtualGeometryRendererFeature>().FirstOrDefault();

        /// <summary>True when the active renderer has the feature and it is enabled.</summary>
        public static bool IsInstalled() => FeatureOf(ActiveRenderer()) is VirtualGeometryRendererFeature f && f.isActive;

        /// <summary>Adds (or enables) the feature on the active renderer. Returns false when there is no URP renderer.</summary>
        public static bool Install() => Install(ActiveRenderer());

        public static bool Install(ScriptableRendererData data)
        {
            if (data == null) return false;
            AgesFixes.RemoveMissingRendererFeatures(data); // empty entries from deleted feature scripts
            var existing = FeatureOf(data);
            if (existing != null)
            {
                if (existing.isActive) return true;
                Undo.RecordObject(existing, "Enable Virtual Geometry feature");
                existing.SetActive(true);
                EditorUtility.SetDirty(existing);
                return true;
            }
            var feature = ScriptableObject.CreateInstance<VirtualGeometryRendererFeature>();
            feature.name = "Virtual Geometry";
            Undo.RegisterCreatedObjectUndo(feature, "Add Virtual Geometry feature");
            Undo.RecordObject(data, "Add Virtual Geometry feature");
            AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long localId);
            var so = new SerializedObject(data);
            var features = so.FindProperty("m_RendererFeatures");
            var map = so.FindProperty("m_RendererFeatureMap");
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            map.arraySize++;
            map.GetArrayElementAtIndex(map.arraySize - 1).longValue = localId;
            so.ApplyModifiedProperties();
            EditorUtility.SetDirty(data);
            AssetDatabase.SaveAssetIfDirty(data);
            return true;
        }
    }
}
