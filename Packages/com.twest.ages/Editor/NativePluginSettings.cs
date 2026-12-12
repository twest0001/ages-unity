// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorTools
{
    /// <summary>
    /// Import settings for the binaries scripts/build.sh --install copies in.
    /// Only the loader is a plugin of the Editor; system libraries are opened by
    /// the loader (never bound by Unity) and are shipped with players.
    /// </summary>
    public static class NativePluginSettings
    {
        /// <summary>How many packaged binaries have import settings that Configure would change.</summary>
        public static int Pending()
        {
            int pending = 0;
            foreach (var importer in PluginImporter.GetAllImporters())
            {
                string path = importer.assetPath;
                if (path.StartsWith("Packages/com.twest.ages") && path.Contains("/Plugins/") && !IsConfigured(importer, path)) pending++;
            }
            return pending;
        }

        static bool IsConfigured(PluginImporter importer, string path)
        {
            bool windows = path.EndsWith(".dll");
            bool loader = Path.GetFileNameWithoutExtension(path).EndsWith("ages_loader");
            var mine = windows ? BuildTarget.StandaloneWindows64 : BuildTarget.StandaloneLinux64;
            var other = windows ? BuildTarget.StandaloneLinux64 : BuildTarget.StandaloneWindows64;
            return !importer.GetCompatibleWithAnyPlatform() && importer.GetCompatibleWithEditor() == loader &&
                   importer.GetCompatibleWithPlatform(mine) && !importer.GetCompatibleWithPlatform(other) &&
                   importer.GetPlatformData(mine, "CPU") == "x86_64";
        }

        [MenuItem("Tools/AGES/Configure Native Plugins")]
        public static int Configure()
        {
            int changed = 0;
            foreach (var importer in PluginImporter.GetAllImporters())
            {
                string path = importer.assetPath;
                if (!path.StartsWith("Packages/com.twest.ages") || !path.Contains("/Plugins/")) continue;
                bool windows = path.EndsWith(".dll");
                bool loader = Path.GetFileNameWithoutExtension(path).EndsWith("ages_loader");
                var mine = windows ? BuildTarget.StandaloneWindows64 : BuildTarget.StandaloneLinux64;
                var other = windows ? BuildTarget.StandaloneLinux64 : BuildTarget.StandaloneWindows64;
                if (IsConfigured(importer, path)) continue;
                importer.SetCompatibleWithAnyPlatform(false);
                importer.SetCompatibleWithEditor(loader);
                if (loader)
                {
                    importer.SetEditorData("OS", windows ? "Windows" : "Linux");
                    importer.SetEditorData("CPU", "x86_64");
                }
                importer.SetCompatibleWithPlatform(BuildTarget.StandaloneWindows, false);
                importer.SetCompatibleWithPlatform(BuildTarget.StandaloneOSX, false);
                importer.SetCompatibleWithPlatform(other, false);
                importer.SetCompatibleWithPlatform(mine, true);
                importer.SetPlatformData(mine, "CPU", "x86_64");
                importer.SaveAndReimport();
                changed++;
            }
            Debug.Log($"[ages] native plugin import settings: {changed} changed");
            return changed;
        }
    }
}
