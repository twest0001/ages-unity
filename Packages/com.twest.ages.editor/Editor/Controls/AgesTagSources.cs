// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    public struct TagInfo
    {
        public string Name;
        /// <summary>Parent tag, or null. For dotted names with no parent, the prefix is used.</summary>
        public string Parent;
        public string Source;
    }

    /// <summary>
    /// Every tag known in the project, from all registered sources. AGES systems share one
    /// tag registry; a package registers its source once (InitializeOnLoad). Assets of any
    /// type named "TagRegistry" with a "tags" list of {name, parent} are picked up
    /// automatically. Comparison is case-insensitive, like ages_tag_id.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // registrations outlive Play sessions
    public static class AgesTagSources
    {
        sealed class Source
        {
            public Func<IEnumerable<TagInfo>> List;
            public Action<string> Add;
        }

        static readonly Dictionary<string, Source> s_Sources = new Dictionary<string, Source>();

        static AgesTagSources()
        {
            foreach (var type in TypeCache.GetTypesDerivedFrom<ScriptableObject>().Where(t => t.Name == "TagRegistry" && !t.IsAbstract))
            {
                var t = type;
                Register("asset:" + t.FullName, () => FromAssets(t));
            }
        }

        /// <param name="add">Optional: adds a tag to this source (used by "Add tag" fixes). Should record Undo.</param>
        public static void Register(string id, Func<IEnumerable<TagInfo>> list, Action<string> add = null) =>
            s_Sources[id] = new Source { List = list, Add = add };

        public static void Unregister(string id) => s_Sources.Remove(id);

        public static bool CanAdd => s_Sources.Values.Any(s => s.Add != null);

        public static void Add(string tag) => s_Sources.Values.FirstOrDefault(s => s.Add != null)?.Add(tag);

        /// <summary>All tags, de-duplicated, optionally only under <paramref name="root"/> (inclusive).</summary>
        public static List<TagInfo> All(string root = null)
        {
            var byName = new Dictionary<string, TagInfo>(StringComparer.OrdinalIgnoreCase);
            foreach (var kv in s_Sources)
            {
                IEnumerable<TagInfo> list;
                try { list = kv.Value.List()?.ToList(); }
                catch (Exception e) { Debug.LogException(e); continue; }
                if (list == null) continue;
                foreach (var t in list)
                {
                    if (string.IsNullOrEmpty(t.Name) || byName.ContainsKey(t.Name)) continue;
                    var info = t;
                    if (string.IsNullOrEmpty(info.Parent))
                    {
                        int dot = info.Name.LastIndexOf('.');
                        info.Parent = dot > 0 ? info.Name.Substring(0, dot) : null;
                    }
                    info.Source = info.Source ?? kv.Key;
                    byName[info.Name] = info;
                }
            }
            var result = byName.Values.ToList();
            if (!string.IsNullOrEmpty(root)) result = result.Where(t => IsUnder(t.Name, root, byName)).ToList();
            return result.OrderBy(t => Path(t, byName), StringComparer.OrdinalIgnoreCase).ToList();
        }

        public static bool Exists(string tag) =>
            !string.IsNullOrEmpty(tag) && All().Any(t => string.Equals(t.Name, tag, StringComparison.OrdinalIgnoreCase));

        /// <summary>"Status/Stun" style path for menus, following parents.</summary>
        public static string Path(TagInfo t, IReadOnlyDictionary<string, TagInfo> byName)
        {
            var parts = new List<string>();
            var cur = t;
            for (int depth = 0; depth < 32; depth++)
            {
                int dot = cur.Name.LastIndexOf('.');
                parts.Add(dot >= 0 && cur.Parent != null && cur.Name.StartsWith(cur.Parent + ".", StringComparison.OrdinalIgnoreCase)
                    ? cur.Name.Substring(dot + 1) : cur.Name);
                if (string.IsNullOrEmpty(cur.Parent)) break;
                if (!byName.TryGetValue(cur.Parent, out var parent))
                {
                    parts.Add(cur.Parent);
                    break;
                }
                cur = parent;
            }
            parts.Reverse();
            return string.Join("/", parts);
        }

        static bool IsUnder(string name, string root, IReadOnlyDictionary<string, TagInfo> byName)
        {
            string cur = name;
            for (int depth = 0; depth < 32 && !string.IsNullOrEmpty(cur); depth++)
            {
                if (string.Equals(cur, root, StringComparison.OrdinalIgnoreCase)) return true;
                cur = byName.TryGetValue(cur, out var t) ? t.Parent : null;
            }
            return false;
        }

        static IEnumerable<TagInfo> FromAssets(Type type)
        {
            foreach (string guid in AssetDatabase.FindAssets("t:" + type.Name))
            {
                var asset = AssetDatabase.LoadAssetAtPath(AssetDatabase.GUIDToAssetPath(guid), type);
                if (asset == null) continue;
                var so = new SerializedObject(asset);
                var tags = so.FindProperty("tags");
                if (tags == null || !tags.isArray) continue;
                for (int i = 0; i < tags.arraySize; i++)
                {
                    var e = tags.GetArrayElementAtIndex(i);
                    var name = e.FindPropertyRelative("name");
                    var parent = e.FindPropertyRelative("parent");
                    if (name == null) continue;
                    yield return new TagInfo { Name = name.stringValue, Parent = parent?.stringValue, Source = asset.name };
                }
            }
        }
    }
}
