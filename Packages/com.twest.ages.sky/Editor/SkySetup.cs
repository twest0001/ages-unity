// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Sky.Components;
using Ages.Sky.Rendering;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>Adds the renderer feature to URP and builds a sky in the open scene.</summary>
    public static class SkySetup
    {
        public static UniversalRenderPipelineAsset ActiveUrp => GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;

        static ScriptableRendererData[] Renderers(UniversalRenderPipelineAsset asset)
        {
            if (asset == null) return new ScriptableRendererData[0];
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            return Enumerable.Range(0, list.arraySize)
                .Select(i => list.GetArrayElementAtIndex(i).objectReferenceValue as ScriptableRendererData)
                .Where(d => d != null).ToArray();
        }

        /// <summary>True when every renderer of the active URP asset draws the sky.</summary>
        public static bool FeatureInstalled
        {
            get
            {
                var renderers = Renderers(ActiveUrp);
                return renderers.Length > 0 &&
                       renderers.All(r => r.rendererFeatures.Any(f => f is AgesSkyRendererFeature s && s.isActive));
            }
        }

        public static void InstallFeature()
        {
            var renderers = Renderers(ActiveUrp);
            if (renderers.Length == 0)
            {
                Debug.LogWarning("[ages:sky] The active render pipeline is not URP: set a URP asset in Project Settings > Graphics.");
                return;
            }
            foreach (var data in renderers) Install(data);
        }

        static void Install(ScriptableRendererData data)
        {
            var existing = data.rendererFeatures.OfType<AgesSkyRendererFeature>().FirstOrDefault();
            if (existing != null)
            {
                if (!existing.isActive)
                {
                    Undo.RecordObject(existing, "Enable AGES Sky feature");
                    existing.SetActive(true);
                    EditorUtility.SetDirty(existing);
                }
                return;
            }
            var feature = ScriptableObject.CreateInstance<AgesSkyRendererFeature>();
            feature.name = "AGES Sky";
            feature.shaders.Assign();
            Undo.RegisterCreatedObjectUndo(feature, "Add AGES Sky feature");
            Undo.RecordObject(data, "Add AGES Sky feature");
            AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long id);

            var serialized = new SerializedObject(data);
            var features = serialized.FindProperty("m_RendererFeatures");
            var map = serialized.FindProperty("m_RendererFeatureMap");
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            map.arraySize++;
            map.GetArrayElementAtIndex(map.arraySize - 1).longValue = id;
            serialized.ApplyModifiedProperties();
            EditorUtility.SetDirty(data);
            AssetDatabase.SaveAssetIfDirty(data);
        }

        /// <summary>The scene's directional light: the one lighting settings name, else the first.</summary>
        static Light FindSun()
        {
            if (RenderSettings.sun != null) return RenderSettings.sun;
            return Object.FindObjectsByType<Light>().FirstOrDefault(l => l.type == LightType.Directional);
        }

        [MenuItem("Tools/AGES/Sky/Create Default Sky")]
        [MenuItem("GameObject/AGES/Sky/Sky (Atmosphere, Fog, Sun)", false, 10)]
        public static void CreateDefaultSky()
        {
            Undo.SetCurrentGroupName("Create AGES sky");
            int group = Undo.GetCurrentGroup();
            var env = AgesSkyEnvironment.Active;
            if (env == null)
            {
                var root = new GameObject("AGES Sky");
                Undo.RegisterCreatedObjectUndo(root, "Create AGES sky");
                env = Undo.AddComponent<AgesSkyEnvironment>(root);
                Undo.AddComponent<AgesSkyAtmosphere>(root);
                Undo.AddComponent<AgesHeightFog>(root);
            }

            if (SkyRegistry<AgesSkyLight>.First == null)
            {
                var sun = FindSun();
                if (sun == null)
                {
                    var go = new GameObject("Sun");
                    Undo.RegisterCreatedObjectUndo(go, "Create sun");
                    sun = Undo.AddComponent<Light>(go);
                    sun.type = LightType.Directional;
                    sun.shadows = LightShadows.Soft;
                    go.transform.rotation = Quaternion.Euler(35f, 135f, 0f);
                }
                Undo.RecordObject(sun, "Make sun");
                Undo.AddComponent<AgesSkyLight>(sun.gameObject);
            }
            InstallFeature();
            Undo.CollapseUndoOperations(group);
            Selection.activeObject = env.gameObject;
        }

        [MenuItem("GameObject/AGES/Sky/Local Fog Volume", false, 11)]
        static void CreateFogVolume(MenuCommand command) => Create<AgesLocalFogVolume>("Local Fog Volume", command);

        [MenuItem("GameObject/AGES/Sky/Volumetric Clouds", false, 12)]
        static void CreateClouds(MenuCommand command) => Create<AgesVolumetricClouds>("Volumetric Clouds", command);

        static void Create<T>(string name, MenuCommand command) where T : Component
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Undo.AddComponent<T>(go);
            var view = SceneView.lastActiveSceneView;
            if (command.context == null && view != null) go.transform.position = view.pivot;
            Selection.activeObject = go;
        }

        [MenuItem("Tools/AGES/Sky/Add Renderer Feature To Active URP Asset")]
        static void InstallMenu() => InstallFeature();

        // The sky writes RenderSettings; a saved scene keeps the scene's own values.
        [InitializeOnLoadMethod]
        static void KeepScenesClean()
        {
            UnityEditor.SceneManagement.EditorSceneManager.sceneSaving += (scene, path) =>
            {
                var env = AgesSkyEnvironment.Active;
                if (env == null) return;
                env.RestoreRenderSettings();
                EditorApplication.delayCall += () =>
                {
                    if (env != null) env.ApplyRenderSettings();
                };
            };
        }
    }
}
