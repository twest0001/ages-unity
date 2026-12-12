// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>
    /// Builders for the common setup steps. Types are named by string so the editor kit needs no reference to a
    /// system's assembly: a system that is not installed simply has no such type and gives no step.
    /// </summary>
    public static class AgesSetupKit
    {
        /// <summary>A class of a base type by simple name (any namespace), or null.</summary>
        public static Type FindType(Type baseType, string name) =>
            TypeCache.GetTypesDerivedFrom(baseType).FirstOrDefault(t => t.Name == name && !t.IsAbstract && !t.IsGenericTypeDefinition);

        static bool InScene(Type type) => Object.FindObjectsByType(type, FindObjectsInactive.Include, FindObjectsSortMode.None).Length > 0;

        /// <summary>The feature is on the default renderer.</summary>
        public static AgesSetupStep RendererFeature(string featureTypeName, string label = null)
        {
            var type = FindType(typeof(ScriptableObject), featureTypeName);
            if (type == null) return null;
            string nice = label ?? ObjectNames.NicifyVariableName(featureTypeName.Replace("Ages", "").Replace("RendererFeature", "").Replace("Feature", "")).Trim();
            return new AgesSetupStep
            {
                Name = nice + " renderer feature",
                Detail = $"Adds the {nice} feature to the default URP renderer.",
                IsDone = () => { var d = AgesFixes.DefaultRendererData(); return d == null || AgesFixes.HasRendererFeature(d, type); },
                Apply = () => AgesFixes.AddRendererFeature(AgesFixes.DefaultRendererData(), type),
            };
        }

        /// <summary>An object with these components exists in the open scene (the first name is the main component).</summary>
        public static AgesSetupStep SceneObject(string objectName, string detail, Action<GameObject> init, params string[] componentNames)
        {
            var types = componentNames.Select(n => FindType(typeof(Component), n)).ToArray();
            if (types.Length == 0 || types.Any(t => t == null)) return null;
            return new AgesSetupStep
            {
                Name = objectName,
                Detail = detail,
                SceneScope = true,
                IsDone = () => InScene(types[0]),
                Apply = () =>
                {
                    var go = new GameObject(objectName);
                    Undo.RegisterCreatedObjectUndo(go, "Create " + objectName);
                    foreach (var t in types) Undo.AddComponent(go, t);
                    init?.Invoke(go);
                },
            };
        }

        /// <summary>Adds a component to the scene's main camera (a camera is made when the scene has none).</summary>
        public static AgesSetupStep OnCamera(string componentName, string detail)
        {
            var type = FindType(typeof(Component), componentName);
            if (type == null) return null;
            return new AgesSetupStep
            {
                Name = ObjectNames.NicifyVariableName(componentName) + " on the main camera",
                Detail = detail,
                SceneScope = true,
                IsDone = () => InScene(type),
                Apply = () => Undo.AddComponent(EnsureCamera().gameObject, type),
            };
        }

        /// <summary>The scene's main camera, or a new one with a listener.</summary>
        public static Camera EnsureCamera()
        {
            var cam = Camera.main ?? Object.FindAnyObjectByType<Camera>();
            if (cam != null) return cam;
            var go = new GameObject("Main Camera") { tag = "MainCamera" };
            Undo.RegisterCreatedObjectUndo(go, "Create Main Camera");
            go.transform.SetPositionAndRotation(new Vector3(0, 1, -10), Quaternion.identity);
            cam = Undo.AddComponent<Camera>(go);
            Undo.AddComponent<AudioListener>(go);
            return cam;
        }

        /// <summary>The scene's directional light, or a new sun.</summary>
        public static Light EnsureSun()
        {
            var sun = RenderSettings.sun != null ? RenderSettings.sun : Object.FindObjectsByType<Light>(FindObjectsSortMode.None).FirstOrDefault(l => l.type == LightType.Directional);
            if (sun != null) return sun;
            var go = new GameObject("Sun");
            Undo.RegisterCreatedObjectUndo(go, "Create Sun");
            sun = Undo.AddComponent<Light>(go);
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            go.transform.rotation = Quaternion.Euler(50f, -30f, 0f);
            return sun;
        }

        /// <summary>One asset of the type exists below Assets; if none does, a default one is made under the AGES folder.</summary>
        public static AgesSetupStep DefaultAsset(string assetTypeName, string system, string label = null)
        {
            var type = FindType(typeof(ScriptableObject), assetTypeName);
            if (type == null) return null;
            string nice = label ?? ObjectNames.NicifyVariableName(assetTypeName.Replace("Ages", "")).Trim();
            return new AgesSetupStep
            {
                Name = "Default " + nice.ToLowerInvariant(),
                Detail = $"Creates a default {nice} in {AgesPaths.Shared(system)} when the project has none.",
                IsDone = () => AssetExists(type),
                Apply = () => AgesFixes.CreateAsset(type, system, nice),
            };
        }

        /// <summary>True when an asset of the type is below Assets (the AGES root included).</summary>
        public static bool AssetExists(Type type) => AssetDatabase.FindAssets("t:" + type.Name, new[] { "Assets" }).Length > 0;

        /// <summary>A layer name is in the Tags and Layers list.</summary>
        public static AgesSetupStep Layer(string layerName)
        {
            return new AgesSetupStep
            {
                Name = $"Layer '{layerName}'",
                Detail = $"Adds the layer '{layerName}' to Project Settings > Tags and Layers.",
                IsDone = () => LayerMask.NameToLayer(layerName) >= 0,
                Apply = () => SetFreeLayer(layerName),
            };
        }

        static void SetFreeLayer(string layerName)
        {
            var tagManager = new SerializedObject(AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/TagManager.asset")[0]);
            var layers = tagManager.FindProperty("layers");
            for (int i = 8; i < layers.arraySize; i++)
            {
                var layer = layers.GetArrayElementAtIndex(i);
                if (!string.IsNullOrEmpty(layer.stringValue)) continue;
                layer.stringValue = layerName;
                tagManager.ApplyModifiedProperties();
                return;
            }
            Debug.LogWarning($"[ages] No free layer slot for '{layerName}'. Free one in Project Settings > Tags and Layers.");
        }

        /// <summary>A tag name is in the Tags list.</summary>
        public static AgesSetupStep Tag(string tagName)
        {
            return new AgesSetupStep
            {
                Name = $"Tag '{tagName}'",
                Detail = $"Adds the tag '{tagName}' to Project Settings > Tags and Layers.",
                IsDone = () => UnityEditorInternal.InternalEditorUtility.tags.Contains(tagName),
                Apply = () => UnityEditorInternal.InternalEditorUtility.AddTag(tagName),
            };
        }

        /// <summary>A bool on the active URP pipeline asset (read as serialized data, so no render pipeline reference).</summary>
        public static AgesSetupStep UrpOption(string property, string name, string detail)
        {
            bool previous = false;
            return new AgesSetupStep
            {
                Name = name,
                Detail = detail,
                IsDone = () =>
                {
                    var asset = GraphicsSettings.currentRenderPipeline;
                    var p = asset != null ? new SerializedObject(asset).FindProperty(property) : null;
                    return p == null || p.boolValue;
                },
                Apply = () =>
                {
                    var so = new SerializedObject(GraphicsSettings.currentRenderPipeline);
                    var p = so.FindProperty(property);
                    previous = p.boolValue;
                    p.boolValue = true;
                    so.ApplyModifiedProperties();
                    AssetDatabase.SaveAssetIfDirty(so.targetObject);
                },
                Revert = () =>
                {
                    var so = new SerializedObject(GraphicsSettings.currentRenderPipeline);
                    so.FindProperty(property).boolValue = previous;
                    so.ApplyModifiedProperties();
                    AssetDatabase.SaveAssetIfDirty(so.targetObject);
                },
            };
        }

        /// <summary>Keeps non-null steps (a builder returns null for a type the project does not have).</summary>
        public static IEnumerable<AgesSetupStep> Of(params AgesSetupStep[] steps) => steps.Where(s => s != null);
    }
}
