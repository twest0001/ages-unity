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
    /// The setup of the systems whose needs are a renderer feature, a project setting, a scene object or a default
    /// asset. A system with more to do has its own <see cref="IAgesSystemSetup"/> in its editor assembly (sky,
    /// shadows, post, water). Systems not listed here need nothing and show Ready.
    /// </summary>
    static class AgesBuiltInSetups
    {
        sealed class Spec : IAgesSystemSetup
        {
            readonly Func<IEnumerable<AgesSetupStep>> _steps;
            public Spec(string package, Func<IEnumerable<AgesSetupStep>> steps) { Package = package; _steps = steps; }
            public string Package { get; }
            public IEnumerable<AgesSetupStep> Steps() => _steps();
        }

        const string Pkg = "com.twest.ages.";

        static Spec S(string name, Func<IEnumerable<AgesSetupStep>> steps) => new Spec(name.StartsWith("com.") ? name : Pkg + name, steps);

        public static IEnumerable<IAgesSystemSetup> Create()
        {
            // Rendering: the renderer feature, then what the feature reads.
            yield return S("gi", () => AgesSetupKit.Of(
                AgesSetupKit.RendererFeature("AgesGIRendererFeature", "Dynamic global illumination"),
                AgesSetupKit.SceneObject("GI World", "Adds a GI World with automatic objects, so every mesh takes part.", go =>
                {
                    var so = new SerializedObject(go.GetComponent(AgesSetupKit.FindType(typeof(Component), "AgesGIWorld")));
                    var automatic = so.FindProperty("automaticObjects");
                    if (automatic != null) { automatic.boolValue = true; so.ApplyModifiedProperties(); }
                }, "AgesGIWorld"),
                AgesSetupKit.DefaultAsset("AgesGIQuality", "GI", "GI quality")));
            yield return S("manylight", () => AgesSetupKit.Of(
                AgesSetupKit.RendererFeature("AgesManyLightRendererFeature", "Many lights"),
                DeferredRendering()));
            yield return S("sdf", () => AgesSetupKit.Of(AgesSetupKit.RendererFeature("AgesSdfRendererFeature", "Distance fields")));
            yield return S("sslight", () => AgesSetupKit.Of(
                AgesSetupKit.RendererFeature("AgesScreenSpaceRendererFeature", "Screen space lighting"),
                AgesSetupKit.UrpOption("m_RequireDepthTexture", "Depth texture", "Turns on the URP asset's Depth Texture, which screen space lighting reads.")));
            yield return S("volume", () => AgesSetupKit.Of(AgesSetupKit.RendererFeature("AgesVolumetricsFeature", "Volumetrics")));
            yield return S("vt", () => AgesSetupKit.Of(
                AgesSetupKit.RendererFeature("AgesVtRendererFeature", "Virtual texturing"),
                VirtualTextureVolume(),
                AgesSetupKit.DefaultAsset("AgesVirtualTextureQuality", "Virtual Textures", "virtual texture quality")));
            yield return S("com.twest.virtualgeometry", () => AgesSetupKit.Of(AgesSetupKit.RendererFeature("VirtualGeometryRendererFeature", "Virtual geometry")));

            // World and gameplay: a starter object and default assets.
            yield return S("camera", () => AgesSetupKit.Of(
                AgesSetupKit.OnCamera("AgesCameraBrain", "Adds a Camera Brain to the main camera (a camera is made when the scene has none)."),
                AgesSetupKit.DefaultAsset("AgesCameraSet", "Camera", "camera set")));
            yield return S("wind", () => AgesSetupKit.Of(
                AgesSetupKit.SceneObject("Wind", "Adds a global wind source.", null, "WindSource")));
            yield return S("input", () => AgesSetupKit.Of(
                ActiveInputHandling(),
                AgesSetupKit.DefaultAsset("AgesInputContext", "Input", "mapping context")));

            // Default assets only.
            yield return Assets("ability", "Ability", "AbilityDatabase", "AttributeSchema");
            yield return Assets("crowd", "Crowd", "LaneProfile", "CrowdAgentType");
            yield return Assets("envq", "Environment Query", "AgesSenseSettings", "AgesTeamTable");
            yield return Assets("ephem", "Ephem", "AgesDayProfile");
            yield return Assets("move", "Movement", "AgesMovementSet");
            yield return Assets("nav", "Navigation", "NavAgentType", "NavAreaTable", "NavQueryFilter");
            yield return Assets("physics", "Physics", "AgesCollisionSettings", "AgesPhysicsMaterial");
            yield return Assets("replay", "Replay", "ReplayRecorderSettings", "ReplayPlayerSettings");
            yield return Assets("stream", "World Streaming", "StreamingSettings");
            yield return Assets("uiflow", "UI Flow", "UiLayerSetup", "UiActionSet");
        }

        static Spec Assets(string package, string system, params string[] types) =>
            S(package, () => types.Select(t => AgesSetupKit.DefaultAsset(t, system)).Where(s => s != null));

        /// <summary>The default renderer draws in Deferred or Deferred+ (many lights reads the G-buffer).</summary>
        static AgesSetupStep DeferredRendering()
        {
            int previous = -1;
            return new AgesSetupStep
            {
                Name = "Deferred rendering",
                Detail = "Switches the default URP renderer to Deferred; many lights reads its G-buffer and does nothing otherwise.",
                IsDone = () =>
                {
                    var data = AgesFixes.DefaultRendererData();
                    var mode = data != null ? new SerializedObject(data).FindProperty("m_RenderingMode") : null;
                    return mode == null || mode.intValue == 1 || mode.intValue == 3;
                },
                Apply = () =>
                {
                    var so = new SerializedObject(AgesFixes.DefaultRendererData());
                    var mode = so.FindProperty("m_RenderingMode");
                    previous = mode.intValue;
                    mode.intValue = 1;
                    so.ApplyModifiedProperties();
                    AssetDatabase.SaveAssetIfDirty(so.targetObject);
                },
                Revert = () =>
                {
                    if (previous < 0) return;
                    var so = new SerializedObject(AgesFixes.DefaultRendererData());
                    so.FindProperty("m_RenderingMode").intValue = previous;
                    so.ApplyModifiedProperties();
                    AssetDatabase.SaveAssetIfDirty(so.targetObject);
                },
            };
        }

        static AgesSetupStep VirtualTextureVolume()
        {
            var volumeType = AgesSetupKit.FindType(typeof(Component), "AgesVirtualTextureVolume");
            var textureType = AgesSetupKit.FindType(typeof(ScriptableObject), "AgesVirtualTexture");
            if (volumeType == null || textureType == null) return null;
            return new AgesSetupStep
            {
                Name = "Virtual texture volume",
                Detail = $"Adds a virtual texture and a volume object that holds it ({AgesPaths.Shared("Virtual Textures")}).",
                SceneScope = true,
                IsDone = () => Object.FindObjectsByType(volumeType, FindObjectsInactive.Include, FindObjectsSortMode.None).Length > 0,
                Apply = () =>
                {
                    var go = new GameObject("Virtual Texture Volume");
                    Undo.RegisterCreatedObjectUndo(go, "Create Virtual Texture Volume");
                    var volume = Undo.AddComponent(go, volumeType);
                    var existing = AssetDatabase.FindAssets("t:" + textureType.Name, new[] { "Assets" }).Select(AssetDatabase.GUIDToAssetPath).FirstOrDefault();
                    var texture = existing != null ? AssetDatabase.LoadAssetAtPath(existing, textureType) : AgesFixes.CreateAsset(textureType, "Virtual Textures", "Virtual Texture");
                    AgesFixes.Assign(volume, "virtualTexture", texture);
                },
            };
        }

        /// <summary>Active Input Handling is Input System or Both (device input arrives with the new package).</summary>
        static AgesSetupStep ActiveInputHandling()
        {
            int previous = 0;
            const string Path = "ProjectSettings/ProjectSettings.asset";
            SerializedProperty Handler(out SerializedObject so)
            {
                so = new SerializedObject(AssetDatabase.LoadAllAssetsAtPath(Path)[0]);
                return so.FindProperty("activeInputHandler");
            }
            return new AgesSetupStep
            {
                Name = "Active input handling",
                Detail = "Sets Player Settings > Active Input Handling to Both, so the Input System package receives device input (the editor asks for a restart).",
                IsDone = () => { var p = Handler(out _); return p == null || p.intValue != 0; },
                Apply = () => { var p = Handler(out var so); previous = p.intValue; p.intValue = 2; so.ApplyModifiedProperties(); },
                Revert = () => { var p = Handler(out var so); p.intValue = previous; so.ApplyModifiedProperties(); },
            };
        }
    }
}
