// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    /// <summary>
    /// The per-model "Enable Virtual Geometry" import setting. It is stored in the model importer's user data, so it is
    /// kept in the .meta file and travels with the model in version control.
    /// </summary>
    public static class VGImportFlag
    {
        const string Key = "ages.vg=1";

        public static bool IsEnabled(AssetImporter importer) =>
            importer != null && importer.userData != null && importer.userData.Contains(Key);

        public static bool IsEnabled(string assetPath) => IsEnabled(AssetImporter.GetAtPath(assetPath));

        /// <summary>Sets the flag without importing. Returns true when the user data changed.</summary>
        public static bool Set(AssetImporter importer, bool enabled)
        {
            if (importer == null || IsEnabled(importer) == enabled) return false;
            string rest = (importer.userData ?? "").Replace(Key, "").Trim();
            importer.userData = enabled ? (rest.Length == 0 ? Key : rest + " " + Key) : rest;
            return true;
        }

        /// <summary>Sets the flag and reimports the model, which rebuilds (or removes) its data.</summary>
        public static void SetAndReimport(string assetPath, bool enabled)
        {
            var importer = AssetImporter.GetAtPath(assetPath);
            if (Set(importer, enabled)) importer.SaveAndReimport();
        }
    }

    /// <summary>Draws the checkbox at the top of the model importer inspector.</summary>
    [InitializeOnLoad]
    static class VGImportInspector
    {
        static VGImportInspector() => Editor.finishedDefaultHeaderGUI += OnHeader;

        static void OnHeader(Editor editor)
        {
            if (!(editor.target is ModelImporter importer)) return;
            EditorGUI.BeginChangeCheck();
            bool on = EditorGUILayout.ToggleLeft(
                new GUIContent("Enable Virtual Geometry",
                    "Build virtual geometry data for this model's static meshes and rebuild it whenever the model is reimported. " +
                    "Use Window > AGES > Virtual Geometry to add the renderer to scene objects."),
                VGImportFlag.IsEnabled(importer));
            if (EditorGUI.EndChangeCheck()) VGImportFlag.SetAndReimport(importer.assetPath, on);
        }
    }

    /// <summary>Rebuilds virtual geometry data after a model is reimported.</summary>
    sealed class VGModelPostprocessor : AssetPostprocessor
    {
        void OnPreprocessModel()
        {
            // A model imported for the first time starts with the project default.
            if (assetImporter.importSettingsMissing && VGProjectSettings.instance.enableOnNewImports)
                VGImportFlag.Set(assetImporter, true);
        }

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (!VGProjectSettings.instance.autoRebuild) return;
            foreach (string path in imported)
                if (AssetImporter.GetAtPath(path) is ModelImporter) VGAuto.QueueModel(path);
        }
    }
}
