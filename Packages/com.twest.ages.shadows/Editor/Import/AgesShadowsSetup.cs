// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Setting a project and scene up for virtual shadow maps, and the checks (with
// fixes) shared by the inspectors, the Validate command and the batch validator.
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Editor
{
    public static class AgesShadowsSetup
    {
        public static UniversalRenderPipelineAsset ActivePipeline => GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;

        /// <summary>The URP asset's "Use Rendering Layers", which has no public setter.</summary>
        public static void SetRenderingLayers(UniversalRenderPipelineAsset asset, bool on)
        {
            var so = new SerializedObject(asset);
            so.FindProperty("m_SupportsLightLayers").boolValue = on;
            so.ApplyModifiedProperties(); // records Undo and dirties the asset
        }

        /// <summary>The default renderer of the active URP asset, or null.</summary>
        public static ScriptableRendererData ActiveRenderer()
        {
            var asset = ActivePipeline;
            if (asset == null) return null;
            var so = new SerializedObject(asset);
            var list = so.FindProperty("m_RendererDataList");
            int index = so.FindProperty("m_DefaultRendererIndex").intValue;
            return index >= 0 && index < list.arraySize ? list.GetArrayElementAtIndex(index).objectReferenceValue as ScriptableRendererData : null;
        }

        public static AgesShadowsRendererFeature FindFeature(ScriptableRendererData data) =>
            data == null ? null : data.rendererFeatures.OfType<AgesShadowsRendererFeature>().FirstOrDefault(f => f != null);

        public static AgesShadowsRendererFeature AddFeature(ScriptableRendererData data, AgesShadowSettings settings = null)
        {
            var existing = FindFeature(data);
            if (existing != null) return existing;
            return (AgesShadowsRendererFeature)AddFeatureOfType(data, typeof(AgesShadowsRendererFeature), "AgesShadows",
                f => ((AgesShadowsRendererFeature)f).settings = settings);
        }

        static ScriptableRendererFeature AddFeatureOfType(ScriptableRendererData data, System.Type type, string name,
                                                          System.Action<ScriptableRendererFeature> init)
        {
            var feature = (ScriptableRendererFeature)ScriptableObject.CreateInstance(type);
            feature.name = name;
            init?.Invoke(feature);
            Undo.RegisterCreatedObjectUndo(feature, "Add " + name);
            if (EditorUtility.IsPersistent(data)) AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long id);
            var so = new SerializedObject(data);
            var list = so.FindProperty("m_RendererFeatures");
            var map = so.FindProperty("m_RendererFeatureMap");
            int i = list.arraySize;
            list.arraySize = i + 1;
            list.GetArrayElementAtIndex(i).objectReferenceValue = feature;
            map.arraySize = i + 1;
            map.GetArrayElementAtIndex(i).longValue = id;
            so.ApplyModifiedProperties();
            data.SetDirty();
            if (EditorUtility.IsPersistent(data)) AssetDatabase.SaveAssetIfDirty(data);
            return feature;
        }

        /// <summary>
        /// The virtual-geometry feature that still draws into URP's shadow map, or null. Looked up by type name: this
        /// package does not depend on virtual geometry.
        /// </summary>
        public static ScriptableRendererFeature VirtualGeometryShadows(ScriptableRendererData data) =>
            data == null ? null : data.rendererFeatures.FirstOrDefault(f =>
            {
                if (f == null || !f.isActive || f.GetType().FullName != "VirtualGeometry.VirtualGeometryRendererFeature") return false;
                var cast = new SerializedObject(f).FindProperty("castShadows");
                return cast != null && cast.boolValue;
            });

        static void TurnOffVirtualGeometryShadows(ScriptableRendererFeature feature)
        {
            var so = new SerializedObject(feature);
            so.FindProperty("castShadows").boolValue = false;
            so.ApplyModifiedProperties(); // records Undo and dirties the asset
        }

        public static Light MainDirectionalLight()
        {
            var sun = RenderSettings.sun;
            if (sun != null && sun.type == LightType.Directional && sun.isActiveAndEnabled) return sun;
            return Object.FindObjectsByType<Light>()
                .Where(l => l.type == LightType.Directional && l.isActiveAndEnabled)
                .OrderByDescending(l => l.intensity).FirstOrDefault();
        }

        /// <summary>Everything wrong with the project and open scene, each with a fix when one exists.</summary>
        public static List<AgesIssue> Validate(AgesShadowSettings settings = null, bool scene = true)
        {
            var issues = new List<AgesIssue>();
            var asset = ActivePipeline;
            var data = ActiveRenderer();
            if (asset == null || data == null)
            {
                issues.Add(AgesIssue.Error("Virtual shadow maps need the Universal Render Pipeline as the active pipeline: assign a URP asset in Project Settings > Graphics."));
                return issues;
            }
            var feature = FindFeature(data);
            if (feature == null)
                issues.Add(AgesIssue.Warning($"The active renderer '{data.name}' has no AGES Virtual Shadow Maps feature.", data)
                    .WithFix("Add to active renderer", () => AddFeature(data, settings)));
            if (!asset.useRenderingLayers)
                issues.Add(AgesIssue.Warning("URP's cascade shadows still draw for virtual-shadow-map cameras: the URP asset has Use Rendering Layers off.", asset)
                    .WithFix("Starve URP cascades", () => SetRenderingLayers(asset, true)));
            var vg = VirtualGeometryShadows(data);
            if (feature != null && vg != null)
                issues.Add(AgesIssue.Warning("Virtual geometry still draws into URP's shadow map, which virtual shadow maps replace (its clusters cast through the cluster caster backend).", vg)
                    .WithFix("Turn off VG Cast Shadows", () => TurnOffVirtualGeometryShadows(vg)));
            if (!SystemInfo.supportsComputeShaders)
                issues.Add(AgesIssue.Error($"{SystemInfo.graphicsDeviceType} has no compute shaders, so normal URP shadows are used. Choose Vulkan, Direct3D 12 or Metal in Player Settings."));
            else if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11)
                issues.Add(AgesIssue.Warning("Direct3D 11 has no wave operations; use Direct3D 12 or Vulkan."));
            if (settings != null && SystemInfo.graphicsMemorySize > 0 && settings.PoolBytes / (1024 * 1024) > SystemInfo.graphicsMemorySize / 2)
            {
                int pages = (int)(SystemInfo.graphicsMemorySize / 4L * 1024 * 1024 / (AgesVsmConstants.PageSize * AgesVsmConstants.PageSize * 4 * 2));
                issues.Add(AgesIssue.Warning($"The page pool needs {StatsPanel.Bytes(settings.PoolBytes)}, over half of this GPU's {SystemInfo.graphicsMemorySize} MiB.", settings)
                    .WithFix($"Lower to {pages} pages", () => AgesUndo.Modify(settings, "Lower Page Pool", () => settings.maxPhysicalPages = pages)));
            }
            if (scene)
            {
                var main = MainDirectionalLight();
                if (main == null)
                    issues.Add(AgesIssue.Info("The open scene has no directional light.")
                        .WithFix("Add directional light", () =>
                        {
                            var go = new GameObject("Directional Light");
                            var light = go.AddComponent<Light>();
                            light.type = LightType.Directional;
                            light.shadows = LightShadows.Soft;
                            go.transform.rotation = Quaternion.Euler(50f, -30f, 0f);
                            Undo.RegisterCreatedObjectUndo(go, "Add directional light");
                        }));
                else if (main.GetComponent<AgesShadowLight>() == null)
                    issues.Add(AgesIssue.Warning($"The main light '{main.name}' has no Shadow Light component, so it keeps URP shadows.", main)
                        .WithFix("Add", () => Undo.AddComponent<AgesShadowLight>(main.gameObject)));
                else if (main.shadows == LightShadows.None)
                    issues.Add(AgesIssue.Warning($"The main light '{main.name}' has shadows off.", main)
                        .WithFix("Turn on soft shadows", () => AgesUndo.Modify(main, "Enable Shadows", () => main.shadows = LightShadows.Soft)));
            }
            return issues;
        }

        public struct Summary
        {
            public bool AddedFeature, AddedLight, EnabledLayers, TurnedOffVgShadows;
            public int StaticCasters;
            public override string ToString() =>
                (AddedFeature ? "added the renderer feature, " : "") + (EnabledLayers ? "enabled rendering layers, " : "") +
                (AddedLight ? "added a Shadow Light, " : "") + (TurnedOffVgShadows ? "turned off virtual geometry Cast Shadows, " : "") +
                $"{StaticCasters} static caster hints";
        }

        /// <summary>
        /// Adds the feature to the active renderer, a Shadow Light to the main light
        /// and Static caster hints to renderers flagged Batching Static. One undo step.
        /// </summary>
        public static Summary SetUpScene(AgesShadowSettings settings = null)
        {
            var summary = new Summary();
            using (AgesUndo.Group("Set Up Virtual Shadow Maps"))
            {
                var data = ActiveRenderer();
                if (data != null && FindFeature(data) == null)
                {
                    AddFeature(data, settings);
                    summary.AddedFeature = true;
                }
                var vg = VirtualGeometryShadows(data);
                if (vg != null)
                {
                    TurnOffVirtualGeometryShadows(vg);
                    summary.TurnedOffVgShadows = true;
                }
                var asset = ActivePipeline;
                if (asset != null && !asset.useRenderingLayers)
                {
                    SetRenderingLayers(asset, true);
                    summary.EnabledLayers = true;
                }
                var main = MainDirectionalLight();
                if (main != null && main.GetComponent<AgesShadowLight>() == null)
                {
                    Undo.AddComponent<AgesShadowLight>(main.gameObject);
                    summary.AddedLight = true;
                }
                foreach (var r in Object.FindObjectsByType<MeshRenderer>())
                {
                    var flags = GameObjectUtility.GetStaticEditorFlags(r.gameObject);
                    if ((flags & StaticEditorFlags.BatchingStatic) == 0 || r.shadowCastingMode == ShadowCastingMode.Off ||
                        r.GetComponent<AgesShadowCaster>() != null)
                        continue;
                    var caster = Undo.AddComponent<AgesShadowCaster>(r.gameObject);
                    caster.invalidation = AgesVsmInvalidation.Static;
                    PrefabUtility.RecordPrefabInstancePropertyModifications(caster);
                    summary.StaticCasters++;
                }
            }
            if (!Application.isPlaying) EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return summary;
        }

        [MenuItem("Tools/AGES/Virtual Shadow Maps/Set Up Scene")]
        static void SetUpSceneMenu()
        {
            var summary = SetUpScene();
            Debug.Log($"[ages] shadows set up: {summary}");
            if (SceneView.lastActiveSceneView != null)
                SceneView.lastActiveSceneView.ShowNotification(new GUIContent("Virtual shadow maps: " + summary));
        }

        [MenuItem("GameObject/AGES/Virtual Shadow Maps/Shadowed Sun", false, 10)]
        static void CreateSun(MenuCommand command)
        {
            var go = new GameObject("Sun", typeof(Light));
            var light = go.GetComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = LightShadows.Soft;
            go.transform.rotation = Quaternion.Euler(50, -30, 0);
            go.AddComponent<AgesShadowLight>();
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            AgesUndo.Created(go, "Create Shadowed Sun");
            Selection.activeGameObject = go;
        }

        [MenuItem("Tools/AGES/Virtual Shadow Maps/Validate")]
        static void ValidateMenu()
        {
            var issues = Validate();
            if (issues.Count == 0) Debug.Log("[ages] shadows: nothing to fix");
            foreach (var i in issues)
                if (i.Severity == AgesSeverity.Error) Debug.LogError("[ages] shadows: " + i.Message, i.Context);
                else Debug.LogWarning("[ages] shadows: " + i.Message, i.Context);
        }
    }
}
