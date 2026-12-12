// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Step 2 of the split: serialized references between units (they must share a cell,
    /// because Unity keeps no references across scenes), a content signature per unit (so
    /// an unchanged cell is not rewritten), and scripts that look things up at runtime,
    /// which the scan cannot see.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class ReferenceScanner
    {
        static readonly Regex s_Hidden = new Regex(
            @"GameObject\.Find\w*\s*\(|FindObjectsByType|FindObjectsOfType|FindFirstObjectByType|FindAnyObjectByType|FindObjectOfType|static\s+[\w<>]+\s+[Ii]nstance\b");

        static readonly HashSet<string> s_Skip = new HashSet<string>
        {
            "m_ObjectHideFlags", "m_CorrespondingSourceObject", "m_PrefabInstance", "m_PrefabAsset", "m_PrefabInternal",
            "m_GameObject", "m_Father", "m_Children", "m_Component", "m_RootOrder", "m_LocalEulerAnglesHint",
        };

        public static List<(int from, int to)> Scan(IReadOnlyList<Unit> units, List<AgesIssue> issues,
                                                    System.Action<float> progress = null)
        {
            var owner = new Dictionary<GameObject, int>();
            var paths = new Dictionary<GameObject, string>();
            for (int i = 0; i < units.Count; i++) Index(units[i].go.transform, i, units[i].path, owner, paths);

            var refs = new List<(int, int)>();
            var seen = new HashSet<(int, int)>();
            var scripts = new Dictionary<MonoScript, bool>();
            var hidden = new SortedDictionary<string, (int count, Object context)>(System.StringComparer.Ordinal);

            for (int i = 0; i < units.Count; i++)
            {
                if ((i & 511) == 0) progress?.Invoke(i / (float)units.Count);
                var hash = Fnv64.New();
                foreach (var t in units[i].go.GetComponentsInChildren<Transform>(true))
                {
                    var go = t.gameObject;
                    hash.Add(paths[go]);
                    hash.Add(go.name);
                    hash.Add(go.tag);
                    hash.Add(go.layer);
                    hash.Add(go.activeSelf ? 1 : 0);
                    hash.Add((int)GameObjectUtility.GetStaticEditorFlags(go));
                    if (PrefabUtility.IsAnyPrefabInstanceRoot(go))
                        hash.Add(PrefabUtility.GetPrefabAssetPathOfNearestInstanceRoot(go));
                    foreach (var c in go.GetComponents<Component>())
                    {
                        if (c == null)
                        {
                            issues.Add(AgesIssue.Warning($"'{units[i].label}' has a missing script on '{go.name}'."));
                            hash.Add("missing");
                            continue;
                        }
                        hash.Add(c.GetType().FullName);
                        Walk(c, i, owner, paths, ref hash, refs, seen);
                        if (c is MonoBehaviour mb) CheckHidden(mb, scripts, hidden);
                    }
                }
                units[i].signature = hash.value;
            }

            foreach (var pair in hidden)
            {
                var script = pair.Value.context;
                issues.Add(AgesIssue.Warning(
                    $"{pair.Key} looks objects up at runtime ({pair.Value.count} instances). The split cannot see such " +
                    "references: mark what it needs with Stream Always Loaded, or find it after its cell activates.",
                    script).WithFix("Open script", () => AssetDatabase.OpenAsset(script)));
            }
            return refs;
        }

        static void Index(Transform t, int unit, string path, Dictionary<GameObject, int> owner,
                          Dictionary<GameObject, string> paths)
        {
            owner[t.gameObject] = unit;
            paths[t.gameObject] = path;
            for (int c = 0; c < t.childCount; c++) Index(t.GetChild(c), unit, path + "/" + c, owner, paths);
        }

        static void Walk(Component component, int unit, Dictionary<GameObject, int> owner, Dictionary<GameObject, string> paths,
                         ref Fnv64 hash, List<(int, int)> refs, HashSet<(int, int)> seen)
        {
            using var so = new SerializedObject(component);
            var p = so.GetIterator();
            bool enter = true;
            while (p.Next(enter))
            {
                enter = true;
                if (s_Skip.Contains(p.name)) { enter = false; continue; }
                switch (p.propertyType)
                {
                    case SerializedPropertyType.Integer: hash.Add(p.longValue); break;
                    case SerializedPropertyType.ArraySize:
                    case SerializedPropertyType.Character:
                    case SerializedPropertyType.LayerMask: hash.Add(p.intValue); break;
                    case SerializedPropertyType.Enum: hash.Add(p.intValue); break;
                    case SerializedPropertyType.Boolean: hash.Add(p.boolValue ? 1 : 0); break;
                    case SerializedPropertyType.Float: hash.Add(p.doubleValue); break;
                    case SerializedPropertyType.String: hash.Add(p.stringValue); enter = false; break;
                    case SerializedPropertyType.Color: hash.Add(p.colorValue.ToString("R")); enter = false; break;
                    case SerializedPropertyType.AnimationCurve:
                        foreach (var k in p.animationCurveValue.keys)
                        {
                            hash.Add(k.time); hash.Add(k.value); hash.Add(k.inTangent); hash.Add(k.outTangent);
                        }
                        enter = false;
                        break;
                    case SerializedPropertyType.ManagedReference: hash.Add(p.managedReferenceFullTypename); break;
                    case SerializedPropertyType.ObjectReference:
                        enter = false;
                        var target = p.objectReferenceValue;
                        if (target == null) { hash.Add(0); break; }
                        if (EditorUtility.IsPersistent(target))
                        {
                            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(target, out string guid, out long id);
                            hash.Add(guid);
                            hash.Add(id);
                            break;
                        }
                        var go = target as GameObject ?? (target as Component)?.gameObject;
                        if (go == null || !owner.TryGetValue(go, out int other))
                        {
                            // A mesh or material embedded in the scene.
                            hash.Add(target.GetType().Name);
                            hash.Add(target.name);
                            if (target is Mesh m) hash.Add(m.vertexCount);
                            break;
                        }
                        hash.Add(paths[go]);
                        hash.Add(target.GetType().Name);
                        if (other != unit && seen.Add((unit, other))) refs.Add((unit, other));
                        break;
                }
            }
        }

        static void CheckHidden(MonoBehaviour mb, Dictionary<MonoScript, bool> cache,
                                SortedDictionary<string, (int, Object)> hidden)
        {
            var script = MonoScript.FromMonoBehaviour(mb);
            if (script == null) return;
            if (!cache.TryGetValue(script, out bool match))
            {
                string path = AssetDatabase.GetAssetPath(script);
                match = !string.IsNullOrEmpty(path) && !path.StartsWith("Packages/com.unity.")
                        && !path.StartsWith("Packages/com.twest.ages") && path.EndsWith(".cs")
                        && s_Hidden.IsMatch(File.ReadAllText(path));
                cache[script] = match;
            }
            if (!match) return;
            string key = mb.GetType().Name;
            hidden[key] = hidden.TryGetValue(key, out var v) ? (v.Item1 + 1, v.Item2) : (1, (Object)script);
        }
    }
}
