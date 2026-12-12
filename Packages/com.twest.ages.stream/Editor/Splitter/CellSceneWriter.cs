// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// What the last split wrote, per file: the signature of the content it came from and
    /// the hash of the file. A file is rewritten only when one of them differs, so a
    /// re-run on the same input changes nothing (Unity gives new scene objects random ids).
    /// </summary>
    [Serializable]
    internal sealed class SplitManifest
    {
        [Serializable]
        public sealed class Entry
        {
            public string path;
            public string content;
            public string file;
            public string bake = "";
        }

        [Serializable]
        public struct UnitCell
        {
            public string path;
            public string cell; // key in hex, or "" for the persistent scene
        }

        /// <summary>GUID of the StreamingSettings used.</summary>
        public string settings;
        /// <summary>GUID and file hash of the source scene, to tell a stale layout.</summary>
        public string source;
        public string sourceHash;
        /// <summary>Where each unit of the source scene went, by sibling-index path.</summary>
        public List<UnitCell> units = new List<UnitCell>();
        public List<Entry> entries = new List<Entry>();
        [NonSerialized] Dictionary<string, Entry> _map;

        Dictionary<string, Entry> Map => _map ?? (_map = entries.ToDictionary(e => e.path, StringComparer.Ordinal));

        public static SplitManifest Load(string path)
        {
            if (!File.Exists(path)) return new SplitManifest();
            try { return JsonUtility.FromJson<SplitManifest>(File.ReadAllText(path)) ?? new SplitManifest(); }
            catch (ArgumentException) { return new SplitManifest(); }
        }

        public bool Unchanged(string path, ulong content) =>
            Map.TryGetValue(path, out var e) && e.content == content.ToString("x16") && e.file == Fnv64.OfFile(path).ToString("x16");

        public Entry Find(string path) => Map.TryGetValue(path, out var e) ? e : null;

        public void Written(string path, ulong content)
        {
            if (!Map.TryGetValue(path, out var e)) { Map[path] = e = new Entry { path = path }; entries.Add(e); }
            e.content = content.ToString("x16");
            e.file = Fnv64.OfFile(path).ToString("x16");
            e.bake = "";
        }

        public void Remove(string path)
        {
            if (Map.TryGetValue(path, out var e)) { entries.Remove(e); Map.Remove(path); }
        }

        public void Save(string path)
        {
            entries.Sort((a, b) => string.CompareOrdinal(a.path, b.path));
            string json = JsonUtility.ToJson(this, true) + "\n";
            if (!File.Exists(path) || File.ReadAllText(path) != json) File.WriteAllText(path, json);
        }

        public static string PathFor(StreamingLayout layout) =>
            Path.ChangeExtension(AssetDatabase.GetAssetPath(layout), null).Replace("_Layout", "") + "_split.json";
    }

    /// <summary>Step 4 of the split: cell scenes with one inactive __CellRoot.</summary>
    internal static class CellSceneWriter
    {
        public const string RootName = "__CellRoot";

        public static void Write(string path, IReadOnlyList<Unit> units)
        {
            EnsureFolder(Path.GetDirectoryName(path));
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Additive);
            try
            {
                var root = new GameObject(RootName);
                SceneManager.MoveGameObjectToScene(root, scene);
                foreach (var u in units)
                {
                    SceneManager.MoveGameObjectToScene(u.go, scene);
                    u.go.transform.SetParent(root.transform, true);
                }
                root.SetActive(false);
                if (!EditorSceneManager.SaveScene(scene, path)) throw new SplitException($"could not save {path}");
            }
            finally { EditorSceneManager.CloseScene(scene, true); }
        }

        public static void EnsureFolder(string folder)
        {
            folder = folder.Replace('\\', '/').TrimEnd('/');
            if (AssetDatabase.IsValidFolder(folder)) return;
            string parent = Path.GetDirectoryName(folder).Replace('\\', '/');
            EnsureFolder(parent);
            AssetDatabase.CreateFolder(parent, Path.GetFileName(folder));
        }

        public static string SafeName(string s) =>
            string.Concat(s.Select(c => char.IsLetterOrDigit(c) || c == '-' || c == '_' ? c : '_'));
    }
}
