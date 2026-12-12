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
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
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

        /// <summary>Tests: the only URP asset the setup looks at (the project's own assets stay untouched).</summary>
        public static UniversalRenderPipelineAsset PipelineOverride { get; set; }

        /// <summary>The URP assets the project can render with: the default one and every quality level's (Game view uses the current level's).</summary>
        public static List<UniversalRenderPipelineAsset> AllPipelines()
        {
            var list = new List<UniversalRenderPipelineAsset>();
            if (PipelineOverride != null)
            {
                list.Add(PipelineOverride);
                return list;
            }
            void Add(RenderPipelineAsset a)
            {
                if (a is UniversalRenderPipelineAsset urp && !list.Contains(urp)) list.Add(urp);
            }
            Add(GraphicsSettings.defaultRenderPipeline);
            Add(QualitySettings.renderPipeline);
            for (int i = 0; i < QualitySettings.count; i++) Add(QualitySettings.GetRenderPipelineAssetAt(i));
            return list;
        }

        /// <summary>The renderer assets of a URP asset, in renderer-index order (null entries dropped).</summary>
        public static List<ScriptableRendererData> RenderersOf(UniversalRenderPipelineAsset asset)
        {
            var result = new List<ScriptableRendererData>();
            if (asset == null) return result;
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            for (int i = 0; i < list.arraySize; i++)
                if (list.GetArrayElementAtIndex(i).objectReferenceValue is ScriptableRendererData d) result.Add(d);
            return result;
        }

        /// <summary>Every renderer asset of every URP asset the project can render with: the template ships a PC and a Mobile one.</summary>
        public static List<ScriptableRendererData> AllRenderers()
        {
            var result = new List<ScriptableRendererData>();
            foreach (var asset in AllPipelines())
                foreach (var d in RenderersOf(asset))
                    if (!result.Contains(d)) result.Add(d);
            return result;
        }

        /// <summary>The renderer a camera draws with: its Renderer setting when it names one, else the default of the current URP asset.</summary>
        public static ScriptableRendererData RendererOf(Camera camera)
        {
            var asset = ActivePipeline;
            if (asset == null) return null;
            var renderers = RenderersOf(asset);
            int index = camera != null && camera.TryGetComponent<UniversalAdditionalCameraData>(out var extra)
                ? new SerializedObject(extra).FindProperty("m_RendererIndex").intValue : -1;
            return index >= 0 && index < renderers.Count ? renderers[index] : ActiveRenderer();
        }

        public static AgesShadowsRendererFeature FindFeature(ScriptableRendererData data) =>
            data == null ? null : data.rendererFeatures.OfType<AgesShadowsRendererFeature>().FirstOrDefault(f => f != null);

        public static AgesShadowsRendererFeature AddFeature(ScriptableRendererData data, AgesShadowSettings settings = null)
        {
            AgesFixes.RemoveMissingRendererFeatures(data); // empty entries from deleted feature scripts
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
            // The Game view renders with the current quality level's asset and a camera's own renderer, which
            // can be another one than the default (the URP template has a PC and a Mobile renderer).
            foreach (var renderer in AllRenderers())
            {
                var empty = AgesFixes.MissingRendererFeaturesIssue(renderer);
                if (empty != null) issues.Add(empty);
                if (FindFeature(renderer) != null) continue;
                var r = renderer;
                string where = r == data ? $"The active renderer '{r.name}'" : $"The renderer '{r.name}' (used by {UsedBy(r)})";
                issues.Add(AgesIssue.Warning($"{where} has no AGES Virtual Shadow Maps feature, so cameras that render with it keep URP shadows.", r)
                    .WithFix(r == data ? "Add to active renderer" : "Add to renderer", () => AddFeature(r, settings)));
            }
            foreach (var other in AllPipelines())
                if (!other.useRenderingLayers && other != asset)
                {
                    var a = other;
                    issues.Add(AgesIssue.Warning($"URP's cascade shadows still draw for virtual-shadow-map cameras with '{a.name}': it has Use Rendering Layers off.", a)
                        .WithFix("Starve URP cascades", () => SetRenderingLayers(a, true)));
                }
            if (!asset.supportsMainLightShadows)
                issues.Add(AgesIssue.Warning($"The URP asset '{asset.name}' has main light shadows off.", asset)
                    .WithFix("Turn on main light shadows", () =>
                    {
                        var so = new SerializedObject(asset);
                        so.FindProperty("m_MainLightShadowsSupported").boolValue = true;
                        so.ApplyModifiedProperties();
                    }));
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
            var world = AgesShadowWorld.Active;
            if (scene && world != null && world.Stats().caster_count == 0 && SystemInfo.supportsComputeShaders)
            {
                var vgType = System.Type.GetType("VirtualGeometry.VirtualGeometryRenderer, VirtualGeometry.Runtime");
                int vgCount = vgType != null ? Object.FindObjectsByType(vgType).Length : 0;
                bool clusters = world.Backends.Any(b => b.Name.Contains("Virtual geometry"));
                string why = vgCount > 0 && !clusters
                    ? $"The scene has {vgCount} virtual geometry objects, but the virtual geometry shadow casters are not loaded (update com.twest.virtualgeometry and com.twest.ages.shadows to the same release)."
                    : vgCount > 0 ? $"The scene has {vgCount} virtual geometry objects and none of them reached the shadow casters (the cluster data may not be built yet)."
                    : "No enabled renderer casts shadows (check Cast Shadows on the renderers).";
                issues.Add(AgesIssue.Warning("Virtual shadow maps have no casters, so nothing is shadowed. " + why)
                    .WithFix("Rescan casters", () => world.InvalidateAll()));
            }
            if (scene)
            {
                foreach (var camera in GameCameras()) issues.AddRange(CameraIssues(camera));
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
                else if (SystemInfo.supportsComputeShaders)
                    issues.AddRange(VisibilityIssues(main, GameCameras(), wait: !Application.isPlaying));
            }
            return issues;
        }

        /// <summary>Surface Shadow that the fix sets: half the sun still reaches the ground under a cloud, so its shadows show.</summary>
        public const float CloudFixStrength = 0.5f;

        /// <summary>
        /// Shadows that are rendered but cannot be seen from a Game camera: the sky's clouds hide the sun there (with a fix
        /// that lets part of it through), the sun has intensity 0, or its Shadow Strength is faint.
        /// </summary>
        public static List<AgesIssue> VisibilityIssues(Light main, IEnumerable<Camera> cameras, bool wait)
        {
            var issues = new List<AgesIssue>();
            if (main == null) return issues;
            foreach (var camera in cameras)
            {
                string why = AgesShadowSunReach.WhyHidden(main, camera, wait);
                if (why == null) continue;
                var issue = AgesIssue.Warning("Virtual shadow maps are on, but no sun shadows can be seen: " + why + ".", main);
                if (CloudsHideSun(main, camera, false))
                    issue = issue.WithFix($"Let half the sun through (Surface Shadow {CloudFixStrength:0.0})", () => LetSunThroughClouds(main));
                else if (main.shadowStrength < AgesShadowSunReach.VisibleThreshold && main.intensity > 0)
                    issue = issue.WithFix("Shadow Strength 1", () => AgesUndo.Modify(main, "Shadow Strength", () => main.shadowStrength = 1));
                issues.Add(issue);
                break; // one camera is enough to say it
            }
            return issues;
        }

        /// <summary>True when the AGES Sky's cloud shadow lets too little of the sun through over <paramref name="camera"/>.</summary>
        public static bool CloudsHideSun(Light main, Camera camera, bool wait)
        {
            if (main == null || camera == null || AgesShadowSunReach.CloudStrengthProperty(main) == null) return false;
            float cookie = AgesShadowSunReach.CookieAt(main, camera.transform.position, wait);
            return cookie >= 0 && cookie < AgesShadowSunReach.VisibleThreshold;
        }

        /// <summary>Lowers the sky light's Surface Shadow (cloud shadow on surfaces) to <see cref="CloudFixStrength"/>; the clouds themselves stay as they are.</summary>
        public static bool LetSunThroughClouds(Light main)
        {
            var target = AgesShadowSunReach.CloudStrengthProperty(main);
            if (target == null) return false;
            var so = new SerializedObject(target.Value.component);
            var property = so.FindProperty(target.Value.path);
            if (property == null) return false;
            property.floatValue = Mathf.Min(property.floatValue, CloudFixStrength);
            so.ApplyModifiedProperties(); // records Undo and dirties the scene
            return true;
        }

        static string UsedBy(ScriptableRendererData renderer)
        {
            var names = new List<string>();
            foreach (var a in AllPipelines())
                if (RenderersOf(a).Contains(renderer)) names.Add(a.name);
            return names.Count == 0 ? "no URP asset" : string.Join(", ", names);
        }

        /// <summary>The enabled Game cameras of the open scenes.</summary>
        public static List<Camera> GameCameras() =>
            Object.FindObjectsByType<Camera>().Where(c => c.cameraType == CameraType.Game && c.isActiveAndEnabled && c.hideFlags == HideFlags.None).ToList();

        /// <summary>
        /// Why a camera cannot use virtual shadow maps, each with a fix: it renders with a renderer that lacks the feature,
        /// has Render Shadows off, or is an overlay camera (those use the shadows of their base camera).
        /// </summary>
        public static List<AgesIssue> CameraIssues(Camera camera)
        {
            var issues = new List<AgesIssue>();
            if (camera == null || ActivePipeline == null) return issues;
            camera.TryGetComponent<UniversalAdditionalCameraData>(out var extra);
            if (extra != null && extra.renderType == CameraRenderType.Overlay) return issues; // shadowed through its base camera
            var renderer = RendererOf(camera);
            if (renderer != null && FindFeature(renderer) == null)
                issues.Add(AgesIssue.Warning($"Camera '{camera.name}' renders with the renderer '{renderer.name}', which has no AGES Virtual Shadow Maps feature, so it keeps URP shadows.", camera)
                    .WithFix("Add to its renderer", () => AddFeature(renderer)));
            if (extra != null && !extra.renderShadows)
                issues.Add(AgesIssue.Warning($"Camera '{camera.name}' has Render Shadows off, so it draws no shadows.", camera)
                    .WithFix("Turn on Render Shadows", () => AgesUndo.Modify(extra, "Enable Camera Shadows", () => extra.renderShadows = true)));
            if (extra != null && extra.renderType == CameraRenderType.Base && camera.targetTexture == null && camera.cameraType == CameraType.Game)
            {
                if (SystemInfo.supportsComputeShaders == false)
                    issues.Add(AgesIssue.Error($"Camera '{camera.name}' cannot use virtual shadow maps: the graphics device has no compute shaders."));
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
        /// Adds the feature to every renderer of every URP asset (all quality levels), a Shadow Light to the main light
        /// and Static caster hints to renderers flagged Batching Static. One undo step.
        /// </summary>
        public static Summary SetUpScene(AgesShadowSettings settings = null)
        {
            var summary = new Summary();
            using (AgesUndo.Group("Set Up Virtual Shadow Maps"))
            {
                var data = ActiveRenderer();
                foreach (var renderer in AllRenderers())
                {
                    if (FindFeature(renderer) == null)
                    {
                        AddFeature(renderer, settings);
                        summary.AddedFeature = true;
                    }
                    var vg = VirtualGeometryShadows(renderer);
                    if (vg != null)
                    {
                        TurnOffVirtualGeometryShadows(vg);
                        summary.TurnedOffVgShadows = true;
                    }
                }
                foreach (var asset in AllPipelines())
                    if (!asset.useRenderingLayers)
                    {
                        SetRenderingLayers(asset, true);
                        summary.EnabledLayers = true;
                    }
                foreach (var camera in GameCameras())
                    if (camera.TryGetComponent<UniversalAdditionalCameraData>(out var extra) && !extra.renderShadows)
                    {
                        Undo.RecordObject(extra, "Enable Camera Shadows");
                        extra.renderShadows = true;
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
