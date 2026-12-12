// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using PackageInfo = UnityEditor.PackageManager.PackageInfo;
using PackageSource = UnityEditor.PackageManager.PackageSource;
using UnityEngine;

namespace Ages.EditorTools
{
    /// <summary>
    /// Import settings for the binaries scripts/build.sh --install copies in.
    /// Only the loader is a plugin of the Editor; system libraries are opened by
    /// the loader (never bound by Unity) and are shipped with players. The Unity audio
    /// plugin shim also loads in the Editor. Libraries in packages the user cannot edit
    /// (git or registry installs live in Library/PackageCache) are never flagged: they
    /// ship with correct settings (scripts/check_plugin_metas.py) and nothing here could stick.
    /// </summary>
    public static class NativePluginSettings
    {
        /// <summary>True for the libraries the Editor itself loads: the loader and the Unity audio plugin shim.</summary>
        public static bool IsEditorLibrary(string path)
        {
            string name = Path.GetFileNameWithoutExtension(path);
            return name.EndsWith("ages_loader") || name.Contains("AudioPluginAgesGraph");
        }

        /// <summary>True when the importer is one of ours that the user can change (editable package).</summary>
        static bool IsCandidate(string path)
        {
            if (!path.StartsWith("Packages/com.twest.ages") || !path.Contains("/Plugins/")) return false;
            var info = PackageInfo.FindForAssetPath(path);
            return info == null || info.source == PackageSource.Embedded || info.source == PackageSource.Local;
        }

        /// <summary>How many packaged binaries have import settings that Configure would change.</summary>
        public static int Pending()
        {
            int pending = 0;
            foreach (var importer in PluginImporter.GetAllImporters())
            {
                string path = importer.assetPath;
                if (IsCandidate(path) && !IsConfigured(importer, path)) pending++;
            }
            return pending;
        }

        static bool IsConfigured(PluginImporter importer, string path)
        {
            bool windows = path.EndsWith(".dll");
            bool editor = IsEditorLibrary(path);
            var mine = windows ? BuildTarget.StandaloneWindows64 : BuildTarget.StandaloneLinux64;
            var other = windows ? BuildTarget.StandaloneLinux64 : BuildTarget.StandaloneWindows64;
            return !importer.GetCompatibleWithAnyPlatform() && importer.GetCompatibleWithEditor() == editor &&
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
                if (!IsCandidate(path)) continue;
                bool windows = path.EndsWith(".dll");
                bool loader = IsEditorLibrary(path);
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
