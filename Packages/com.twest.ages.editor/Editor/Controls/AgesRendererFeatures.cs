// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>Project Settings > AGES > Setup. Saved in ProjectSettings/AgesSetup.asset.</summary>
    [FilePath("ProjectSettings/AgesSetup.asset", FilePathAttribute.Location.ProjectFolder)]
    sealed class AgesSetupSettings : ScriptableSingleton<AgesSetupSettings>
    {
        [SerializeField] public bool automaticRendererFeatures = true;
        [SerializeField] public bool automaticBackgroundBuilds = true;
        public void Persist() => Save(true);
    }

    /// <summary>
    /// Adds the URP renderer feature a component needs when that component appears in an open scene, so nobody has to
    /// open the renderer asset by hand. The pairs are listed by type name, so a package that is not installed is
    /// skipped. Turn it off with <see cref="Automatic"/> (Project Settings); the Hub then lists what is missing.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesRendererFeatures
    {
        /// <summary>Component type name, then the renderer feature type it needs.</summary>
        static readonly (string component, string feature)[] s_Table =
        {
            ("AgesSkyEnvironment", "AgesSkyRendererFeature"),
            ("AgesGIWorld", "AgesGIRendererFeature"),
            ("AgesManyLightSource", "AgesManyLightRendererFeature"),
            ("AgesShadowLight", "AgesShadowsRendererFeature"),
            ("AgesVirtualTextureVolume", "AgesVtRendererFeature"),
            ("AgesWaterManager", "AgesWaterRendererFeature"),
            ("AgesWaterSurface", "AgesWaterRendererFeature"),
            ("AgesSparseVolume", "AgesVolumetricsFeature"),
            ("AgesSubsurface", "AgesScreenSpaceRendererFeature"),
            ("AgesContactShadowLight", "AgesScreenSpaceRendererFeature"),
        };

        static readonly List<(Type component, Type feature)> s_Registered = new List<(Type, Type)>();
        static List<(Type component, Type feature)> s_Resolved;

        /// <summary>True (default) when features are added on their own. Saved in ProjectSettings/AgesSetup.asset.</summary>
        public static bool Automatic
        {
            get => AgesSetupSettings.instance.automaticRendererFeatures;
            set
            {
                AgesSetupSettings.instance.automaticRendererFeatures = value;
                AgesSetupSettings.instance.Persist();
            }
        }

        /// <summary>Adds a pair beside the built-in list (for packages outside the AGES family, and for tests).</summary>
        public static void Register(Type component, Type feature)
        {
            s_Registered.Add((component, feature));
            s_Resolved = null;
        }

        public static void Unregister(Type component, Type feature)
        {
            s_Registered.Remove((component, feature));
            s_Resolved = null;
        }

        /// <summary>Every pair whose component and feature types exist in this project.</summary>
        public static IReadOnlyList<(Type component, Type feature)> Pairs()
        {
            if (s_Resolved != null) return s_Resolved;
            var result = new List<(Type, Type)>(s_Registered);
            foreach (var (component, feature) in s_Table)
            {
                var c = Find(typeof(Component), component);
                var f = Find(typeof(ScriptableObject), feature);
                if (c != null && f != null) result.Add((c, f));
            }
            return s_Resolved = result;
        }

        static Type Find(Type baseType, string name) =>
            TypeCache.GetTypesDerivedFrom(baseType).FirstOrDefault(t => t.Name == name && !t.IsAbstract && (t.Namespace ?? "").StartsWith("Ages"));

        /// <summary>The feature types that components of the open scenes need and the renderer data does not have.</summary>
        public static List<Type> MissingForOpenScenes(ScriptableObject rendererData)
        {
            var missing = new List<Type>();
            if (rendererData == null) return missing;
            foreach (var (component, feature) in Pairs())
            {
                if (missing.Contains(feature) || AgesFixes.HasRendererFeature(rendererData, feature)) continue;
                if (Object.FindObjectsByType(component, FindObjectsInactive.Include, FindObjectsSortMode.None).Length > 0)
                    missing.Add(feature);
            }
            return missing;
        }

        /// <summary>
        /// Adds the missing features to the renderer data (the default renderer when null), as one Undo step.
        /// Returns the feature names added.
        /// </summary>
        public static List<string> EnsureForOpenScenes(ScriptableObject rendererData = null)
        {
            var added = new List<string>();
            rendererData = rendererData != null ? rendererData : AgesFixes.DefaultRendererData();
            if (rendererData == null || IsReadOnly(rendererData)) return added;
            var missing = MissingForOpenScenes(rendererData);
            if (missing.Count == 0) return added;
            using (AgesUndo.Group("Add AGES renderer features"))
                foreach (var type in missing)
                {
                    var feature = AgesFixes.AddRendererFeature(rendererData, type);
                    if (feature != null) added.Add(feature.name);
                }
            return added;
        }

        static bool IsReadOnly(Object asset) => AssetDatabase.GetAssetPath(asset).StartsWith("Packages/");

        // Waits until edits stop (1 s), and the scene search itself runs once per batch, not once per change.
        static readonly AgesWorkQueue s_Queue = new AgesWorkQueue("Renderer features");

        [InitializeOnLoadMethod]
        static void Hook()
        {
            EditorSceneManager.sceneOpened += (_, __) => Request();
            EditorApplication.hierarchyChanged += Request;
            ObjectFactory.componentWasAdded += _ => Request();
            AgesBackground.RegisterBuilder("Renderer features", () =>
            {
                var added = EnsureForOpenScenes();
                return added.Count;
            });
            Request();
        }

        static void Request()
        {
            if (Automatic) s_Queue.Add("scan", Scan);
        }

        static void Scan()
        {
            if (!Automatic) return;
            var added = EnsureForOpenScenes();
            if (added.Count > 0)
                Debug.Log($"[ages] Added {string.Join(", ", added)} to the default renderer, because the open scene uses it. " +
                          "Turn this off in Project Settings > AGES > Setup.");
        }
    }
}
