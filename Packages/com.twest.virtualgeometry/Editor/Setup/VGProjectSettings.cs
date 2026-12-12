// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    /// <summary>Virtual Geometry project settings, saved in ProjectSettings/VirtualGeometry.asset (shared through version control).</summary>
    [FilePath("ProjectSettings/VirtualGeometry.asset", FilePathAttribute.Location.ProjectFolder)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class VGProjectSettings : ScriptableSingleton<VGProjectSettings>
    {
        /// <summary>Folder name below the AGES root that holds generated virtual geometry data.</summary>
        public const string System = "VirtualGeometry";

        [Tooltip("Meshes with fewer triangles than this are left as ordinary meshes.")]
        public int minTriangles = 1024;
        [Tooltip("Convert only objects marked Static. Moving objects are drawn as ordinary meshes.")]
        public bool staticOnly = true;
        [Tooltip("When converting a scene, also add renderers to objects that belong to prefab instances, as prefab overrides. Off: convert the prefab assets instead.")]
        public bool overridePrefabInstances;
        [Tooltip("New model imports start with Enable Virtual Geometry ticked.")]
        public bool enableOnNewImports;
        [Tooltip("Rebuild stale virtual geometry data when a scene opens or a model is reimported.")]
        public bool autoRebuild = true;

        public void Persist() => Save(true);

        /// <summary>The folder of the generated .vgeo files (below the AGES root, never the Assets root).</summary>
        public static string DataFolder => Ages.EditorKit.AgesPaths.Shared(System);
    }
}
