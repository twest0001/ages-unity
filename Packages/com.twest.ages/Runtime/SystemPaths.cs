// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEngine;

namespace Ages
{
    /// <summary>
    /// Where a system library is found.
    /// Editor: native/out/&lt;preset&gt;/ when it exists (developer override, the folder
    /// the hot-swap watcher polls), else the package's Plugins folder.
    /// Player: &lt;Game&gt;_Data/Plugins/x86_64/ (seen in a Linux build; Unity documents
    /// the same folder for Windows), loaded in place with no shadow copy.
    /// </summary>
    public static class SystemPaths
    {
        static bool Windows => Application.platform == RuntimePlatform.WindowsEditor || Application.platform == RuntimePlatform.WindowsPlayer;

        public static string FileName(string system) => Windows ? $"ages_{system}.dll" : $"libages_{system}.so";

        public static string ProjectRoot => Path.GetFullPath(Path.Combine(Application.dataPath, ".."));

#if UNITY_EDITOR
        public static string Preset
        {
            get => UnityEditor.EditorPrefs.GetString("Ages.NativePreset", Windows ? "win-release" : "linux-release");
            set => UnityEditor.EditorPrefs.SetString("Ages.NativePreset", value);
        }

        public static string DevOutput(string system) => Path.Combine(ProjectRoot, "native", "out", Preset, FileName(system));

        /// <summary>
        /// The package's folder on disk. Packages/&lt;name&gt; only exists for an embedded package;
        /// one referenced by file:, git or a registry lives elsewhere, so ask the package manager.
        /// </summary>
        public static string PackageRoot(string package)
        {
            var info = UnityEditor.PackageManager.PackageInfo.FindForAssetPath("Packages/" + package);
            return info != null && !string.IsNullOrEmpty(info.resolvedPath)
                ? info.resolvedPath : Path.GetFullPath("Packages/" + package);
        }

        public static string Packaged(string package, string system) =>
            Path.Combine(PackageRoot(package), "Plugins", Windows ? "Windows" : "Linux", "x86_64", FileName(system));

        public static string Packaged(SystemHandle h) => Packaged(h.Package, h.Name);

        public static string Resolve(SystemHandle h)
        {
            string dev = DevOutput(h.Name);
            return File.Exists(dev) ? dev : Packaged(h);
        }
#else
        public static string Resolve(SystemHandle h)
        {
            string arch = Path.Combine(Application.dataPath, "Plugins", "x86_64", FileName(h.Name));
            string flat = Path.Combine(Application.dataPath, "Plugins", FileName(h.Name));
            return File.Exists(arch) ? arch : flat;
        }
#endif
    }
}
