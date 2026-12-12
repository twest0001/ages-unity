// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>Project Settings > AGES > Generated files. Saved in ProjectSettings/AgesPaths.asset.</summary>
    [FilePath("ProjectSettings/AgesPaths.asset", FilePathAttribute.Location.ProjectFolder)]
    sealed class AgesPathSettings : ScriptableSingleton<AgesPathSettings>
    {
        [SerializeField] public string root = AgesPaths.DefaultRoot;
        [SerializeField] public bool sceneDataNextToScene = true;
        public void Persist() => Save(true);
    }

    /// <summary>
    /// Where AGES puts the assets it creates or bakes. Never the Assets root:
    /// shared settings and quality assets go to &lt;root&gt;/&lt;System&gt;/ (default Assets/AGES/&lt;System&gt;/);
    /// data that belongs to one scene (GI cards, bakes, caches) goes to
    /// &lt;scene folder&gt;/&lt;SceneName&gt;/AGES/&lt;System&gt;/, or &lt;root&gt;/Scenes/&lt;SceneName&gt;/&lt;System&gt;/ when
    /// the project setting says so. References are stored as object references, so moving or
    /// renaming a scene keeps its links; only the folder name no longer matches.
    /// </summary>
    public static class AgesPaths
    {
        public const string DefaultRoot = "Assets/AGES";

        /// <summary>The root of shared generated assets: a folder below Assets, never Assets itself.</summary>
        public static string Root
        {
            get
            {
                string r = (AgesPathSettings.instance.root ?? "").Trim().Replace('\\', '/').TrimEnd('/');
                return r.StartsWith("Assets/") && r.Length > "Assets/".Length ? r : DefaultRoot;
            }
            set
            {
                AgesPathSettings.instance.root = value;
                AgesPathSettings.instance.Persist();
            }
        }

        public static bool SceneDataNextToScene
        {
            get => AgesPathSettings.instance.sceneDataNextToScene;
            set
            {
                AgesPathSettings.instance.sceneDataNextToScene = value;
                AgesPathSettings.instance.Persist();
            }
        }

        /// <summary>Folder of shared assets of one system, for example Assets/AGES/GI.</summary>
        public static string Shared(string system) => string.IsNullOrEmpty(system) ? Root : Root + "/" + Clean(system);

        /// <summary>Folder of the data a system keeps for one scene. An unsaved scene falls back to the shared folder.</summary>
        public static string ForScene(Scene scene, string system)
        {
            return ForScenePath(scene.IsValid() ? scene.path : null, system);
        }

        /// <summary>Same as <see cref="ForScene"/> from a scene asset path (null or empty: not saved yet).</summary>
        public static string ForScenePath(string scenePath, string system)
        {
            if (string.IsNullOrEmpty(scenePath)) return Shared(system);
            string name = Path.GetFileNameWithoutExtension(scenePath);
            if (SceneDataNextToScene)
            {
                string dir = Path.GetDirectoryName(scenePath).Replace('\\', '/');
                return $"{dir}/{name}/AGES/{Clean(system)}";
            }
            return $"{Root}/Scenes/{name}/{Clean(system)}";
        }

        /// <summary>Folder for data of the scene an object is in (a project asset has no scene: shared folder).</summary>
        public static string ForObject(Object sceneObject, string system)
        {
            var go = sceneObject is Component c ? c.gameObject : sceneObject as GameObject;
            return go != null && go.scene.IsValid() ? ForScene(go.scene, system) : Shared(system);
        }

        /// <summary>The active scene's data folder.</summary>
        public static string ForActiveScene(string system) => ForScene(SceneManager.GetActiveScene(), system);

        /// <summary>Creates a folder and its parents.</summary>
        public static string Ensure(string folder)
        {
            if (AssetDatabase.IsValidFolder(folder)) return folder;
            string parent = Path.GetDirectoryName(folder).Replace('\\', '/');
            if (!string.IsNullOrEmpty(parent)) Ensure(parent);
            AssetDatabase.CreateFolder(parent, Path.GetFileName(folder));
            return folder;
        }

        /// <summary>A free asset path in a folder (created when missing).</summary>
        public static string Unique(string folder, string name, string extension = "asset")
        {
            Ensure(folder);
            return AssetDatabase.GenerateUniqueAssetPath($"{folder}/{Clean(name)}.{extension}");
        }

        /// <summary>Saves an object as a new asset in a folder and returns its path.</summary>
        public static string Create(Object asset, string folder, string name, string extension = "asset")
        {
            string path = Unique(folder, name, extension);
            AssetDatabase.CreateAsset(asset, path);
            return path;
        }

        /// <summary>
        /// The folder of a source asset for data generated from it (a cooked skeleton beside its model). A source at the
        /// Assets root, or none, gives the shared folder of the system instead, so nothing lands in the Assets root.
        /// </summary>
        public static string NextTo(string sourceAssetPath, string system)
        {
            string dir = string.IsNullOrEmpty(sourceAssetPath) ? null : Path.GetDirectoryName(sourceAssetPath)?.Replace('\\', '/');
            return string.IsNullOrEmpty(dir) || dir == "Assets" || !dir.StartsWith("Assets") ? Ensure(Shared(system)) : dir;
        }

        /// <summary>True when the path is a file directly in the Assets folder.</summary>
        public static bool IsAtAssetsRoot(string path) => Path.GetDirectoryName(path)?.Replace('\\', '/') == "Assets";

        static string Clean(string s)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s;
        }
    }
}
