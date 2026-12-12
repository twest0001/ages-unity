// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.PackageManager.UI;
using UnityEditor.SceneManagement;
using UnityEngine.SceneManagement;

namespace Ages.EditorKit
{
    /// <summary>
    /// The Hub's one-click sample: imports a package's Package Manager sample (or runs the command that builds its
    /// sample scene) and opens the scene when that is safe. Never shows a dialog: an open scene with unsaved changes
    /// is left alone and the result text says where the sample is.
    /// </summary>
    public static class AgesSamples
    {
        /// <summary>True when the installed package has something to import or build.</summary>
        public static bool Available(CatalogEntry entry, InstalledPackage installed) => installed != null && entry != null && entry.HasSample;

        /// <summary>Imports or builds the sample and returns the text to show the user.</summary>
        public static string Import(CatalogEntry entry, InstalledPackage installed)
        {
            if (!Available(entry, installed)) return entry?.displayName + " has no sample.";
            if (!entry.hasSamples)
                return RunMenu(entry.sampleMenu)
                    ? "Created the " + entry.displayName + " sample."
                    : "The command '" + entry.sampleMenu.Replace("/", " > ") + "' is not available yet. Wait for the compile to finish and try again.";

            var samples = Sample.FindByPackage(entry.name, installed.Version).ToList();
            if (samples.Count == 0) return entry.displayName + " lists a sample but Package Manager cannot find it. Reinstall the package.";
            string first = null;
            foreach (var sample in samples)
            {
                if (!sample.isImported) sample.Import(Sample.ImportOptions.HideImportWindow);
                first ??= sample.importPath;
            }
            AssetDatabase.Refresh();
            string folder = ToAssetPath(first);
            string scene = folder == null ? null : AssetDatabase.FindAssets("t:Scene", new[] { folder }).Select(AssetDatabase.GUIDToAssetPath).OrderBy(p => p).FirstOrDefault();
            if (scene == null)
            {
                string where = folder ?? "Assets/Samples";
                if (string.IsNullOrEmpty(entry.sampleMenu)) return "Imported the " + entry.displayName + " sample into " + where + ". It has no scene: read the README there.";
                // The sample builds its scene from a menu command that lives in the imported code; it exists once that compiles.
                string menu = entry.sampleMenu.Replace("/", " > ");
                return RunMenu(entry.sampleMenu)
                    ? "Imported the " + entry.displayName + " sample into " + where + " and built its scene."
                    : "Imported the " + entry.displayName + " sample into " + where + ". When Unity finishes compiling, run " + menu + " to build its scene.";
            }
            if (AnySceneDirty()) return "Imported the " + entry.displayName + " sample. Save your open scene, then open " + scene + ".";
            EditorSceneManager.OpenScene(scene);
            return "Imported the " + entry.displayName + " sample and opened " + Path.GetFileName(scene) + ".";
        }

        /// <summary>Runs a menu command if its code has compiled; Unity logs an error for a menu that does not exist yet.</summary>
        static bool RunMenu(string path)
        {
            bool exists = TypeCache.GetMethodsWithAttribute<MenuItem>()
                .Any(m => m.GetCustomAttributes(typeof(MenuItem), false).Cast<MenuItem>().Any(a => !a.validate && a.menuItem == path));
            return exists && EditorApplication.ExecuteMenuItem(path);
        }

        static bool AnySceneDirty()
        {
            for (int i = 0; i < SceneManager.sceneCount; i++)
                if (SceneManager.GetSceneAt(i).isDirty) return true;
            return false;
        }

        static string ToAssetPath(string fullPath)
        {
            if (string.IsNullOrEmpty(fullPath)) return null;
            fullPath = fullPath.Replace('\\', '/');
            string data = UnityEngine.Application.dataPath;
            return fullPath.StartsWith(data) ? "Assets" + fullPath.Substring(data.Length) : (fullPath.StartsWith("Assets") ? fullPath : null);
        }
    }
}
