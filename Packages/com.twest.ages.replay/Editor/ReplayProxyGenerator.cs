// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor
{
    /// <summary>A prefab that gets recorded, and what its proxy has to look like.</summary>
    public struct ReplayProxySource
    {
        public GameObject Prefab;
        public ulong ClassKey;
        public string ClassName;
        public ReplayChannelLayout Layout;
    }

    /// <summary>One kind of recorded prefab (recordables, Netcode for GameObjects, ghosts).</summary>
    public interface IReplayProxyProvider
    {
        IEnumerable<ReplayProxySource> Sources();
        /// <summary>Turns the instance into a stand-in: remove what simulates or networks, add receivers.</summary>
        void Prepare(GameObject instance, GameObject source);
    }

    /// <summary>
    /// Makes a prefab variant without networking for every recorded prefab and fills the
    /// catalog. Running it again updates the same files.
    /// </summary>
    public static class ReplayProxyGenerator
    {
        public static List<IReplayProxyProvider> Providers() =>
            TypeCache.GetTypesDerivedFrom<IReplayProxyProvider>()
                .Where(t => !t.IsAbstract && !t.IsInterface)
                .OrderBy(t => t.FullName)
                .Select(t => (IReplayProxyProvider)Activator.CreateInstance(t))
                .ToList();

        /// <summary>Generates every proxy (or only the one of <paramref name="onlyClassKey"/>); returns what happened.</summary>
        public static List<string> Generate(ReplayProxyCatalog catalog, ulong? onlyClassKey = null)
        {
            var log = new List<string>();
            var found = new List<(IReplayProxyProvider provider, ReplayProxySource source)>();
            foreach (var provider in Providers())
                foreach (var source in provider.Sources())
                    if (source.Prefab != null && (onlyClassKey == null || source.ClassKey == onlyClassKey) &&
                        found.All(f => f.source.ClassKey != source.ClassKey))
                        found.Add((provider, source));

            if (found.Count == 0)
            {
                log.Add("No recorded prefabs found.");
                return log;
            }
            string folder = string.IsNullOrEmpty(catalog.generatedFolder) ? "Assets/AGES/Replay/Proxies" : catalog.generatedFolder.TrimEnd('/');
            Directory.CreateDirectory(folder);
            AssetDatabase.Refresh();

            Undo.RecordObject(catalog, "Generate replay proxies");
            int id = Progress.Start("Generating replay proxies");
            try
            {
                for (int i = 0; i < found.Count; i++)
                {
                    var (provider, source) = found[i];
                    Progress.Report(id, i, found.Count, source.Prefab.name);
                    try
                    {
                        int at = catalog.entries.FindIndex(e => e.classKey == source.ClassKey);
                        string path = at >= 0 && catalog.entries[at].proxy != null && catalog.entries[at].source == source.Prefab
                            ? AssetDatabase.GetAssetPath(catalog.entries[at].proxy)
                            : AssetDatabase.GenerateUniqueAssetPath($"{folder}/{source.Prefab.name} Replay.prefab");
                        var proxy = Variant(provider, source.Prefab, path);
                        var entry = new ReplayProxyEntry
                        {
                            classKey = source.ClassKey,
                            className = source.ClassName,
                            proxy = proxy,
                            source = source.Prefab,
                            layout = source.Layout.ToString(),
                        };
                        if (at >= 0) catalog.entries[at] = entry;
                        else catalog.entries.Add(entry);
                        log.Add($"{source.Prefab.name} → {path}");
                    }
                    catch (Exception e)
                    {
                        log.Add($"{source.Prefab.name}: failed, {e.Message}");
                        Debug.LogException(e, source.Prefab);
                    }
                }
            }
            finally
            {
                Progress.Finish(id);
            }
            EditorUtility.SetDirty(catalog);
            AssetDatabase.SaveAssetIfDirty(catalog);
            return log;
        }

        static GameObject Variant(IReplayProxyProvider provider, GameObject source, string path)
        {
            // An instance saved as a prefab becomes a variant, so art changes carry over.
            var instance = (GameObject)PrefabUtility.InstantiatePrefab(source);
            try
            {
                instance.name = Path.GetFileNameWithoutExtension(path);
                provider.Prepare(instance, source);
                Remove(instance, c => c is ReplayRecorder || c is ReplayRecordableSource);
                foreach (var body in instance.GetComponentsInChildren<Rigidbody>(true)) body.isKinematic = true;
                foreach (var body in instance.GetComponentsInChildren<Rigidbody2D>(true)) body.bodyType = RigidbodyType2D.Kinematic;
                if (!instance.TryGetComponent<ReplayProxy>(out _)) instance.AddComponent<ReplayProxy>();
                var saved = PrefabUtility.SaveAsPrefabAsset(instance, path, out bool ok);
                if (!ok) throw new IOException("could not save " + path);
                return saved;
            }
            finally
            {
                Object.DestroyImmediate(instance);
            }
        }

        /// <summary>Removes matching components, dependants first (RequireComponent).</summary>
        public static void Remove(GameObject root, Func<Component, bool> match)
        {
            for (int pass = 0; pass < 8; pass++)
            {
                bool left = false;
                foreach (var c in root.GetComponentsInChildren<Component>(true))
                {
                    if (c == null || c is Transform || !match(c)) continue;
                    if (Required(c)) left = true;
                    else Object.DestroyImmediate(c, true);
                }
                if (!left) return;
            }
            var names = root.GetComponentsInChildren<Component>(true).Where(c => c != null && match(c)).Select(c => c.GetType().Name);
            throw new InvalidOperationException("cannot remove " + string.Join(", ", names) + ": other components require them");
        }

        static bool Required(Component target)
        {
            var type = target.GetType();
            var others = target.GetComponents<Component>().Where(c => c != null && c != target).ToList();
            foreach (var other in others)
                foreach (RequireComponent r in other.GetType().GetCustomAttributes(typeof(RequireComponent), true))
                    foreach (var needed in new[] { r.m_Type0, r.m_Type1, r.m_Type2 })
                        if (needed != null && needed.IsAssignableFrom(type) && !others.Any(o => needed.IsInstanceOfType(o)))
                            return true;
            return false;
        }

        /// <summary>Entries whose source prefab now records another layout than the proxy was made for.</summary>
        public static List<(int index, string was, string now)> Stale(ReplayProxyCatalog catalog)
        {
            var current = new Dictionary<ulong, string>();
            foreach (var provider in Providers())
                foreach (var s in provider.Sources())
                    if (!current.ContainsKey(s.ClassKey)) current.Add(s.ClassKey, s.Layout.ToString());
            var stale = new List<(int, string, string)>();
            for (int i = 0; i < catalog.entries.Count; i++)
            {
                var e = catalog.entries[i];
                if (e.source != null && current.TryGetValue(e.classKey, out var now) && now != e.layout)
                    stale.Add((i, e.layout, now));
            }
            return stale;
        }

        public static IEnumerable<GameObject> AllPrefabs() =>
            AssetDatabase.FindAssets("t:Prefab", new[] { "Assets" })
                .Select(g => AssetDatabase.LoadAssetAtPath<GameObject>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(p => p != null);

        [MenuItem("Tools/AGES/Replay/Generate Proxies")]
        static void GenerateMenu()
        {
            var catalog = ReplayEditorCommon.FindCatalog();
            if (catalog == null)
            {
                catalog = ScriptableObject.CreateInstance<ReplayProxyCatalog>();
                AssetDatabase.CreateAsset(catalog, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Replay"), "ReplayProxyCatalog"));
                Undo.RegisterCreatedObjectUndo(catalog, "Create replay catalog");
            }
            foreach (var line in Generate(catalog)) Debug.Log("[ages:replay] " + line, catalog);
            Selection.activeObject = catalog;
        }

        [MenuItem("Tools/AGES/Replay/Validate Catalog")]
        static void ValidateMenu()
        {
            var catalog = ReplayEditorCommon.FindCatalog();
            if (catalog == null)
            {
                Debug.LogWarning("[ages:replay] there is no proxy catalog to validate");
                return;
            }
            var stale = Stale(catalog);
            foreach (var (index, was, now) in stale)
                Debug.LogWarning($"[ages:replay] {catalog.entries[index].className}: recorded layout changed\n  was {was}\n  now {now}", catalog);
            Debug.Log($"[ages:replay] {catalog.name}: {catalog.entries.Count} entries, {stale.Count} stale", catalog);
            Selection.activeObject = catalog;
        }
    }

    /// <summary>Prefabs that carry a ReplayRecordable.</summary>
    sealed class RecordableProxyProvider : IReplayProxyProvider
    {
        public IEnumerable<ReplayProxySource> Sources()
        {
            foreach (var prefab in ReplayProxyGenerator.AllPrefabs())
            {
                if (!prefab.TryGetComponent<ReplayRecordable>(out var r) || prefab.TryGetComponent<ReplayProxy>(out _)) continue;
                yield return new ReplayProxySource
                {
                    Prefab = prefab,
                    ClassKey = r.EffectiveClassKey,
                    ClassName = prefab.name,
                    Layout = r.BuildLayout(),
                };
            }
        }

        public void Prepare(GameObject instance, GameObject source)
        {
            // ReplayRecordable stays: on a proxy it writes the recorded values back.
        }
    }

    [CustomEditor(typeof(ReplayProxyCatalog))]
    public sealed class ReplayProxyCatalogInspector : AgesInspector
    {
        string _filter = "";
        VisualElementList _rows;
        readonly List<string> _log = new List<string>();

        sealed class VisualElementList : UnityEngine.UIElements.VisualElement { }

        ReplayProxyCatalog Catalog => (ReplayProxyCatalog)target;

        protected override void BuildBody(UnityEngine.UIElements.VisualElement body)
        {
            body.Add(Field("fallback"));
            body.Add(Field("generatedFolder"));

            var buttons = new UnityEngine.UIElements.VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.AddToClassList("ages-wrap");
            var result = new UnityEngine.UIElements.Label();
            result.style.whiteSpace = UnityEngine.UIElements.WhiteSpace.Normal;
            result.AddToClassList("ages-muted");
            buttons.Add(new UnityEngine.UIElements.Button(() => EditorApplication.delayCall += () =>
            {
                result.text = string.Join("\n", ReplayProxyGenerator.Generate(Catalog));
                serializedObject.Update();
                Rebuild();
                Revalidate();
            }) { text = "Generate proxies", tooltip = "Make a variant without networking for every recorded prefab" });
            body.Add(buttons);
            body.Add(result);

            var search = new UnityEditor.UIElements.ToolbarSearchField();
            UnityEngine.UIElements.INotifyValueChangedExtensions.RegisterValueChangedCallback(search, e =>
            {
                _filter = e.newValue ?? "";
                Rebuild();
            });
            body.Add(search);
            _rows = new VisualElementList();
            body.Add(_rows);

            var drop = new UnityEngine.UIElements.Label("Drop prefabs here to add entries by hand");
            drop.AddToClassList("ages-muted");
            drop.style.paddingTop = drop.style.paddingBottom = 8;
            drop.RegisterCallback<UnityEngine.UIElements.DragUpdatedEvent>(_ =>
            {
                if (Dragged().Any()) DragAndDrop.visualMode = DragAndDropVisualMode.Link;
            });
            drop.RegisterCallback<UnityEngine.UIElements.DragPerformEvent>(_ =>
            {
                DragAndDrop.AcceptDrag();
                foreach (var prefab in Dragged()) Add(prefab);
            });
            body.Add(drop);
            Rebuild();
        }

        static IEnumerable<GameObject> Dragged() =>
            DragAndDrop.objectReferences.OfType<GameObject>().Where(AssetDatabase.Contains);

        void Add(GameObject prefab)
        {
            AgesUndo.Modify(Catalog, "Add replay proxy", () => Catalog.entries.Add(new ReplayProxyEntry
            {
                classKey = ReplayRecordable.Hash(AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(prefab))),
                className = prefab.name,
                proxy = prefab,
            }));
            Rebuild();
        }

        void Rebuild()
        {
            _rows.Clear();
            var catalog = Catalog;
            for (int i = 0; i < catalog.entries.Count; i++)
            {
                int index = i;
                var e = catalog.entries[i];
                if (_filter.Length > 0 && (e.className ?? "").IndexOf(_filter, StringComparison.OrdinalIgnoreCase) < 0) continue;
                var row = new UnityEngine.UIElements.VisualElement();
                row.AddToClassList("ages-row");
                var name = new UnityEngine.UIElements.Label(e.className)
                {
                    tooltip = $"class key {e.classKey:x16}\n{e.layout}",
                };
                name.AddToClassList("ages-ellipsis");
                name.style.width = 110;
                var proxy = new UnityEditor.UIElements.ObjectField { objectType = typeof(GameObject), allowSceneObjects = false, value = e.proxy };
                proxy.AddToClassList("ages-grow");
                UnityEngine.UIElements.INotifyValueChangedExtensions.RegisterValueChangedCallback(proxy, v =>
                    AgesUndo.Modify(catalog, "Set replay proxy", () =>
                    {
                        var entry = catalog.entries[index];
                        entry.proxy = v.newValue as GameObject;
                        catalog.entries[index] = entry;
                    }));
                row.Add(name);
                row.Add(proxy);
                row.Add(new UnityEngine.UIElements.Button(() =>
                {
                    AgesUndo.Modify(catalog, "Remove replay proxy", () => catalog.entries.RemoveAt(index));
                    Rebuild();
                    Revalidate();
                }) { text = "−", tooltip = "Remove the entry" });
                _rows.Add(row);
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var catalog = (ReplayProxyCatalog)target;
            foreach (var (index, _, _) in ReplayProxyGenerator.Stale(catalog))
            {
                var e = catalog.entries[index];
                yield return AgesIssue.Warning($"{e.className}: the prefab now records different values than its proxy was made for.", e.source)
                    .WithFix("Regenerate this proxy", () => ReplayProxyGenerator.Generate(catalog, e.classKey));
            }
            foreach (var e in catalog.entries)
                if (e.proxy == null)
                    yield return AgesIssue.Error($"{e.className}: no proxy prefab.", catalog)
                        .WithFix("Regenerate this proxy", () => ReplayProxyGenerator.Generate(catalog, e.classKey));
            foreach (var group in catalog.entries.GroupBy(e => e.classKey).Where(g => g.Count() > 1))
                yield return AgesIssue.Error($"{group.Count()} entries share class key {group.Key:x16}; only the first is used. Delete the extra entries or press Generate proxies again.", catalog);
        }
    }
}
