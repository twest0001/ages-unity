// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.ManyLight.Editor
{
    /// <summary>
    /// Converts the Unity lights of every scene under Assets in one go. Saved scenes cannot be undone with Ctrl+Z, so a
    /// copy of each scene that changed is kept in Library/AgesLightConvertBackup and <see cref="RestoreBackup"/> puts
    /// them back.
    /// </summary>
    public static class AgesProjectLightConverter
    {
        const string BackupFolder = "Library/AgesLightConvertBackup";
        const string Manifest = BackupFolder + "/manifest.txt";

        public static bool HasBackup => File.Exists(Manifest);

        public static IEnumerable<string> AllScenePaths() =>
            AssetDatabase.FindAssets("t:Scene", new[] { "Assets" }).Select(AssetDatabase.GUIDToAssetPath);

        public static int ConvertProject() => ConvertScenes(AllScenePaths());

        /// <summary>Converts the lights of these scenes and saves them. Returns how many lights were converted.</summary>
        public static int ConvertScenes(IEnumerable<string> scenePaths)
        {
            var paths = scenePaths.ToList();
            int converted = 0, changedScenes = 0;
            var backed = new List<string>();
            int progress = Progress.Start("AGES: converting Unity lights in all scenes");
            try
            {
                for (int i = 0; i < paths.Count; i++)
                {
                    Progress.Report(progress, i / (float)paths.Count, Path.GetFileName(paths[i]));
                    var scene = SceneManager.GetSceneByPath(paths[i]);
                    bool opened = !scene.isLoaded;
                    if (opened) scene = EditorSceneManager.OpenScene(paths[i], OpenSceneMode.Additive);
                    else if (scene.isDirty)
                    {
                        Debug.LogWarning($"AGES Many Lights: '{paths[i]}' has unsaved changes and was skipped. Save it and run the conversion again.");
                        continue;
                    }
                    var lights = scene.GetRootGameObjects().SelectMany(r => r.GetComponentsInChildren<Light>(true))
                        .Where(AgesLightConverter.CanConvert).ToList();
                    if (lights.Count > 0)
                    {
                        Backup(paths[i], backed);
                        converted += AgesLightConverter.Convert(lights);
                        EditorSceneManager.SaveScene(scene);
                        changedScenes++;
                    }
                    if (opened) EditorSceneManager.CloseScene(scene, true);
                }
            }
            finally { Progress.Finish(progress); }
            if (backed.Count > 0) File.WriteAllLines(Manifest, backed);
            Debug.Log($"AGES Many Lights: converted {converted} light(s) in {changedScenes} scene(s)." +
                      (changedScenes > 0 ? " Tools > AGES > Many Lights > Undo Convert In All Scenes restores them." : ""));
            return converted;
        }

        static void Backup(string scenePath, List<string> manifest)
        {
            Directory.CreateDirectory(BackupFolder);
            string name = AssetDatabase.AssetPathToGUID(scenePath) + ".unity";
            File.Copy(scenePath, $"{BackupFolder}/{name}", true);
            manifest.Add($"{name}\t{scenePath}");
        }

        /// <summary>Puts back every scene the last project conversion changed. Returns how many.</summary>
        public static int RestoreBackup()
        {
            if (!HasBackup) return 0;
            int restored = 0;
            foreach (string line in File.ReadAllLines(Manifest))
            {
                var parts = line.Split('\t');
                if (parts.Length != 2 || !File.Exists($"{BackupFolder}/{parts[0]}")) continue;
                var open = SceneManager.GetSceneByPath(parts[1]);
                if (open.isLoaded) EditorSceneManager.CloseScene(open, true);
                File.Copy($"{BackupFolder}/{parts[0]}", parts[1], true);
                AssetDatabase.ImportAsset(parts[1], ImportAssetOptions.ForceUpdate);
                restored++;
            }
            Directory.Delete(BackupFolder, true);
            Debug.Log($"AGES Many Lights: restored {restored} scene(s).");
            return restored;
        }
    }
}
