// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>
    /// Building blocks for one-click issue fixes (docs/EDITOR-UX.md section 8): create a default
    /// asset under Assets/AGES/&lt;System&gt;/, assign a reference, add a component, find an object in
    /// the open scenes. Every helper records Undo, so an issue's fix runs inside one Undo group.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesFixes
    {
        static Dictionary<string, Type> s_Defaultable;

        public static string Folder(string system) => AgesPaths.Shared(system);

        /// <summary>Creates every missing folder of an Assets path.</summary>
        public static void EnsureFolder(string assetFolder) => AgesPaths.Ensure(assetFolder);

        /// <summary>Saves a new asset of <paramref name="type"/> under Assets/AGES/&lt;system&gt;/ with a unique name.</summary>
        public static ScriptableObject CreateAsset(Type type, string system, string name = null, Action<ScriptableObject> init = null)
        {
            string folder = Folder(system ?? SystemOf(type));
            EnsureFolder(folder);
            var asset = ScriptableObject.CreateInstance(type);
            init?.Invoke(asset);
            name = string.IsNullOrEmpty(name) ? ObjectNames.NicifyVariableName(type.Name) : name;
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name}.asset"));
            Undo.RegisterCreatedObjectUndo(asset, "Create " + name);
            AssetDatabase.SaveAssets();
            return asset;
        }

        public static T CreateAsset<T>(string system = null, string name = null, Action<T> init = null) where T : ScriptableObject =>
            (T)CreateAsset(typeof(T), system, name, init == null ? (Action<ScriptableObject>)null : o => init((T)o));

        /// <summary>Folder name from [AgesDefaultAsset], or the type's name.</summary>
        public static string SystemOf(Type type) =>
            (Attribute.GetCustomAttribute(type, typeof(AgesDefaultAssetAttribute)) as AgesDefaultAssetAttribute)?.System ?? "Misc";

        /// <summary>Sets an object reference by property path through a SerializedObject (records Undo, runs OnValidate).</summary>
        public static bool Assign(Object owner, string propertyPath, Object value)
        {
            if (owner == null) return false;
            var so = new SerializedObject(owner);
            var p = so.FindProperty(propertyPath);
            if (p == null || p.propertyType != SerializedPropertyType.ObjectReference) return false;
            p.objectReferenceValue = value;
            so.ApplyModifiedProperties();
            return true;
        }

        /// <summary>Creates the default asset of the field's type and assigns it. Null when the field is not an asset reference.</summary>
        public static Object CreateDefaultAndAssign(Object owner, string propertyPath)
        {
            var type = FieldType(owner, propertyPath);
            if (type == null) return null;
            var asset = CreateAsset(type, null);
            Assign(owner, propertyPath, asset);
            return asset;
        }

        /// <summary>The referenced type of an object-reference property that has [AgesDefaultAsset]; else null.</summary>
        public static Type FieldType(Object owner, string propertyPath)
        {
            if (owner == null) return null;
            var p = new SerializedObject(owner).FindProperty(propertyPath);
            return p == null ? null : DefaultableType(p);
        }

        /// <summary>The asset type an object-reference property points at, if that type has [AgesDefaultAsset].</summary>
        public static Type DefaultableType(SerializedProperty p)
        {
            if (p.propertyType != SerializedPropertyType.ObjectReference || p.propertyPath.Contains(".Array.")) return null;
            if (s_Defaultable == null)
                s_Defaultable = TypeCache.GetTypesWithAttribute<AgesDefaultAssetAttribute>()
                    .Where(t => !t.IsAbstract && typeof(ScriptableObject).IsAssignableFrom(t))
                    .GroupBy(t => t.Name).ToDictionary(g => g.Key, g => g.First());
            var m = Regex.Match(p.type, @"PPtr<\$?(\w+)>");
            return m.Success && s_Defaultable.TryGetValue(m.Groups[1].Value, out var type) ? type : null;
        }

        public static T AddComponent<T>(GameObject go) where T : Component => Undo.AddComponent<T>(go);

        /// <summary>Creates a GameObject (Undo registered) with one component.</summary>
        public static T CreateObject<T>(string name) where T : Component
        {
            var go = new GameObject(name);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            return go.AddComponent<T>();
        }

        /// <summary>The first enabled or disabled T in the open scenes, or null.</summary>
        public static T FindInScene<T>() where T : Object => Object.FindAnyObjectByType<T>(FindObjectsInactive.Include);

        /// <summary>Every T in the open scenes (inactive included).</summary>
        public static T[] FindAllInScene<T>() where T : Object => Object.FindObjectsByType<T>(FindObjectsInactive.Include);

        /// <summary>
        /// The default renderer data asset of the active render pipeline asset (URP), or null. Works on
        /// serialized data, so the editor kit needs no render pipeline reference.
        /// </summary>
        public static ScriptableObject DefaultRendererData()
        {
            var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
            if (pipeline == null) return null;
            var so = new SerializedObject(pipeline);
            var list = so.FindProperty("m_RendererDataList");
            if (list == null || list.arraySize == 0) return null;
            int index = Mathf.Clamp(so.FindProperty("m_DefaultRendererIndex")?.intValue ?? 0, 0, list.arraySize - 1);
            return list.GetArrayElementAtIndex(index).objectReferenceValue as ScriptableObject;
        }

        /// <summary>How many entries of the renderer data's feature list point at nothing (a deleted or renamed feature script).</summary>
        public static int CountMissingRendererFeatures(ScriptableObject rendererData)
        {
            if (rendererData == null) return 0;
            var features = new SerializedObject(rendererData).FindProperty("m_RendererFeatures");
            int n = 0;
            for (int i = 0; features != null && i < features.arraySize; i++)
                if (features.GetArrayElementAtIndex(i).objectReferenceValue == null) n++;
            return n;
        }

        /// <summary>Takes the empty entries out of the feature list and its id map. Returns how many were removed.</summary>
        public static int RemoveMissingRendererFeatures(ScriptableObject rendererData)
        {
            if (rendererData == null) return 0;
            var so = new SerializedObject(rendererData);
            var features = so.FindProperty("m_RendererFeatures");
            var map = so.FindProperty("m_RendererFeatureMap");
            if (features == null) return 0;
            Undo.RecordObject(rendererData, "Remove missing renderer features");
            int removed = 0;
            for (int i = features.arraySize - 1; i >= 0; i--)
            {
                if (features.GetArrayElementAtIndex(i).objectReferenceValue != null) continue;
                features.DeleteArrayElementAtIndex(i);
                if (map != null && i < map.arraySize) map.DeleteArrayElementAtIndex(i);
                removed++;
            }
            if (removed == 0) return 0;
            so.ApplyModifiedProperties();
            EditorUtility.SetDirty(rendererData);
            AssetDatabase.SaveAssetIfDirty(rendererData);
            return removed;
        }

        /// <summary>A warning with a Fix button when the renderer data has empty feature entries (URP logs "is missing RendererFeatures"), else null.</summary>
        public static AgesIssue MissingRendererFeaturesIssue(ScriptableObject rendererData)
        {
            int n = CountMissingRendererFeatures(rendererData);
            if (n == 0) return null;
            return AgesIssue.Warning($"The renderer '{rendererData.name}' has {n} empty renderer feature entr{(n == 1 ? "y" : "ies")} (a feature script was deleted or renamed), which URP reports as an error.", rendererData)
                .WithFix("Remove empty entries", () => RemoveMissingRendererFeatures(rendererData));
        }

        /// <summary>True when the renderer data has an active feature of this type.</summary>
        public static bool HasRendererFeature(ScriptableObject rendererData, Type featureType)
        {
            if (rendererData == null) return false;
            var features = new SerializedObject(rendererData).FindProperty("m_RendererFeatures");
            for (int i = 0; features != null && i < features.arraySize; i++)
            {
                var f = features.GetArrayElementAtIndex(i).objectReferenceValue as ScriptableObject;
                if (f != null && featureType.IsInstanceOfType(f)) return true;
            }
            return false;
        }

        /// <summary>
        /// Adds a renderer feature (a ScriptableObject saved inside the renderer data asset, like the
        /// Add Renderer Feature button does). Returns the feature, or the existing one.
        /// </summary>
        public static ScriptableObject AddRendererFeature(ScriptableObject rendererData, Type featureType)
        {
            if (rendererData == null) return null;
            var so = new SerializedObject(rendererData);
            var features = so.FindProperty("m_RendererFeatures");
            var map = so.FindProperty("m_RendererFeatureMap");
            if (features == null || map == null) return null;
            for (int i = 0; i < features.arraySize; i++)
            {
                var existing = features.GetArrayElementAtIndex(i).objectReferenceValue as ScriptableObject;
                if (existing != null && featureType.IsInstanceOfType(existing)) return existing;
            }
            var feature = ScriptableObject.CreateInstance(featureType);
            feature.name = ObjectNames.NicifyVariableName(featureType.Name);
            Undo.RegisterCreatedObjectUndo(feature, "Add " + feature.name);
            AssetDatabase.AddObjectToAsset(feature, rendererData);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long id);
            Undo.RecordObject(rendererData, "Add " + feature.name);
            so.Update();
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            map.arraySize++;
            map.GetArrayElementAtIndex(map.arraySize - 1).longValue = id;
            so.ApplyModifiedProperties();
            EditorUtility.SetDirty(rendererData);
            AssetDatabase.SaveAssets();
            return feature;
        }

        /// <summary>
        /// Opens the AGES Hub so the user can install a package. The Hub's installer is not
        /// available yet: until it is, the message names the package and where to get it.
        /// </summary>
        public static void InstallPackage(string packageName, string displayName)
        {
            string text = $"Install {displayName} ({packageName}) from the AGES Hub or the Package Manager.";
            var hub = AgesHubWindow.Open();
            hub.ShowNotification(new GUIContent(text), 6);
            Debug.Log("[ages:editor] " + text);
        }
    }
}
