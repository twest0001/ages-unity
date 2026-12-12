// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Ability.EditorTools
{
    /// <summary>The tag tree of a registry: add, rename with reference fix-up, remove, find usages.</summary>
    [AgesCapture(760, 560)]
    public sealed class TagManagerWindow : AgesWindow
    {
        [SerializeField] TagRegistry registry;
        TreeView _tree;
        TextField _name;
        VisualElement _usages;
        string _selected;
        string _filter = "";

        protected override string DocsUrl => AbilityDocs.Tools;

        [MenuItem("Window/AGES/Abilities/Tag Manager", priority = 40)]
        [AgesTool("com.twest.ages.ability", "Tag Manager", Description = "Add, rename and find hierarchical tags.", Order = 40)]
        public static void Open()
        {
            var window = GetWindow<TagManagerWindow>();
            window.Show();
        }

        void OnEnable() => titleContent = new GUIContent("Tag Manager", AbilityDocs.Icon("Tag"));

        protected override void BuildContent(VisualElement content)
        {
            if (registry == null) registry = AbilityProject.Registries().FirstOrDefault();
            var pick = new ObjectField("Registry") { objectType = typeof(TagRegistry), value = registry };
            pick.RegisterValueChangedCallback(e =>
            {
                registry = e.newValue as TagRegistry;
                Rebuild();
            });
            content.Add(pick);

            var bar = new Toolbar();
            var search = AddSearch(bar, f =>
            {
                _filter = f ?? "";
                Rebuild();
            });
            search.style.flexGrow = 1;
            bar.Add(new ToolbarButton(() => Importers.Tags(registry, Rebuild)) { text = "Import…", tooltip = "Text list, tag ini or CSV" });
            bar.Add(new ToolbarButton(CreateRegistry) { text = "New registry" });
            content.Add(bar);

            var split = new TwoPaneSplitView(1, 300, TwoPaneSplitViewOrientation.Horizontal);
            split.style.flexGrow = 1;
            _tree = new TreeView
            {
                fixedItemHeight = 18,
                makeItem = () => new Label(),
                selectionType = SelectionType.Single,
            };
            _tree.bindItem = (e, i) =>
            {
                var tag = _tree.GetItemDataForIndex<string>(i);
                ((Label)e).text = tag.Substring(tag.LastIndexOf('.') + 1);
                e.tooltip = tag;
            };
            _tree.selectionChanged += items =>
            {
                _selected = items.OfType<string>().FirstOrDefault();
                ShowSelected();
            };
            split.Add(_tree);

            var side = new ScrollView();
            _name = new TextField("Full name") { isDelayed = false };
            side.Add(_name);
            side.Add(new Button(Add) { text = "Add tag", tooltip = "Adds the name above (and its parents)" });
            side.Add(new Button(Rename) { text = "Rename selected", tooltip = "Renames it, its children and every reference" });
            side.Add(new Button(Remove) { text = "Remove selected" });
            side.Add(new Button(() => ShowUsages(_selected)) { text = "Find usages" });
            _usages = new VisualElement();
            side.Add(_usages);
            split.Add(side);
            content.Add(split);
            Rebuild();
        }

        void CreateRegistry()
        {
            var asset = CreateInstance<TagRegistry>();
            ProjectWindowUtil.CreateAsset(asset, "TagRegistry.asset");
            registry = asset;
        }

        IEnumerable<string> Names()
        {
            if (registry == null) return Enumerable.Empty<string>();
            var all = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var t in registry.tags)
            {
                if (string.IsNullOrEmpty(t.name)) continue;
                all.Add(t.name);
                for (int dot = t.name.IndexOf('.'); dot > 0; dot = t.name.IndexOf('.', dot + 1)) all.Add(t.name.Substring(0, dot));
            }
            return all;
        }

        void Rebuild()
        {
            if (_tree == null) return;
            var names = Names().ToList();
            if (_filter.Length > 0)
            {
                var keep = names.Where(n => n.IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0).ToList();
                names = names.Where(n => keep.Any(k => k.Equals(n, StringComparison.OrdinalIgnoreCase) ||
                                                       k.StartsWith(n + ".", StringComparison.OrdinalIgnoreCase))).ToList();
            }
            int id = 0;
            List<TreeViewItemData<string>> Children(string parent) => names
                .Where(n =>
                {
                    int dot = n.LastIndexOf('.');
                    return string.Equals(dot < 0 ? "" : n.Substring(0, dot), parent, StringComparison.OrdinalIgnoreCase);
                })
                .Select(n => new TreeViewItemData<string>(id++, n, Children(n))).ToList();
            _tree.SetRootItems(Children(""));
            _tree.Rebuild();
            _tree.ExpandAll();
            ShowSelected();
        }

        void ShowSelected()
        {
            if (_name != null && _selected != null) _name.SetValueWithoutNotify(_selected);
            _usages?.Clear();
        }

        string Entered()
        {
            string name = (_name.value ?? "").Trim().Trim('.');
            if (registry == null) Issues.Set(new[] { AgesIssue.Error("Pick or create a registry first") });
            else if (name.Length == 0 || name.Split('.').Any(s => s.Length == 0 || s.Any(char.IsWhiteSpace)))
                Issues.Set(new[] { AgesIssue.Error("A tag is dot-separated words without spaces, like Status.Burning") });
            else
            {
                Issues.Set(Array.Empty<AgesIssue>());
                return name;
            }
            return null;
        }

        void Add()
        {
            var name = Entered();
            if (name == null) return;
            if (!registry.tags.Any(t => string.Equals(t.name, name, StringComparison.OrdinalIgnoreCase)))
                AgesUndo.Modify(registry, "Add tag", () => registry.tags.Add(new TagRegistry.Tag { name = name }));
            Changed(name);
        }

        void Remove()
        {
            if (registry == null || _selected == null) return;
            var users = Usages(_selected).Where(u => u.asset != registry).ToList();
            if (users.Count > 0)
            {
                ShowUsages(_selected);
                Issues.Set(new[] { AgesIssue.Warning($"'{_selected}' is used {users.Count} times; the tag was removed from the registry only") });
            }
            string gone = _selected;
            AgesUndo.Modify(registry, "Remove tag", () => registry.tags.RemoveAll(t => IsOrUnder(t.name, gone)));
            Changed(null);
        }

        void Rename()
        {
            var name = Entered();
            if (name == null || _selected == null || name == _selected) return;
            string old = _selected;
            if (IsOrUnder(name, old) && !string.Equals(name, old, StringComparison.OrdinalIgnoreCase))
            {
                Issues.Set(new[] { AgesIssue.Error("A tag cannot move under itself") });
                return;
            }
            int count = 0;
            using (AgesUndo.Group($"Rename tag {old}"))
            {
                foreach (var (asset, path) in Usages(old).ToList())
                {
                    var so = new SerializedObject(asset);
                    var p = so.FindProperty(path);
                    p.stringValue = name + p.stringValue.Substring(old.Length);
                    so.ApplyModifiedProperties();
                    count++;
                }
            }
            AssetDatabase.SaveAssets();
            Changed(name);
            Issues.Set(new[] { AgesIssue.Info($"Renamed {old} to {name}: {count} values updated") });
        }

        void Changed(string select)
        {
            _selected = select;
            registry.NotifyChanged();
            AbilityProject.Invalidate();
            Rebuild();
        }

        static bool IsOrUnder(string tag, string root) =>
            tag != null && (string.Equals(tag, root, StringComparison.OrdinalIgnoreCase) ||
                            tag.StartsWith(root + ".", StringComparison.OrdinalIgnoreCase));

        /// <summary>String fields holding the tag or a child, in AGES assets and prefabs.</summary>
        internal static IEnumerable<(Object asset, string path)> Usages(string tag)
        {
            var objects = new List<Object>();
            foreach (var guid in AssetDatabase.FindAssets("t:ScriptableObject", new[] { "Assets" }))
                objects.Add(AssetDatabase.LoadAssetAtPath<ScriptableObject>(AssetDatabase.GUIDToAssetPath(guid)));
            foreach (var guid in AssetDatabase.FindAssets("t:Prefab", new[] { "Assets" }))
            {
                var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(AssetDatabase.GUIDToAssetPath(guid));
                if (prefab != null) objects.AddRange(prefab.GetComponentsInChildren<MonoBehaviour>(true));
            }
            foreach (var o in objects)
            {
                if (o == null || !(o.GetType().Namespace ?? "").StartsWith("Ages", StringComparison.Ordinal)) continue;
                var it = new SerializedObject(o).GetIterator();
                while (it.Next(true))
                {
                    if (it.propertyType != SerializedPropertyType.String || !IsOrUnder(it.stringValue, tag)) continue;
                    // Only fields that hold tags: lists called "tags", and fields named for a tag.
                    string path = it.propertyPath;
                    bool holdsTags = path.IndexOf("tag", StringComparison.OrdinalIgnoreCase) >= 0 ||
                                     o is TagRegistry && (it.name == "name" || it.name == "parent");
                    if (holdsTags) yield return (o, path);
                }
            }
        }

        void ShowUsages(string tag)
        {
            _usages.Clear();
            if (tag == null) return;
            var byAsset = Usages(tag).GroupBy(u => u.asset).ToList();
            _usages.Add(new Label($"{byAsset.Count} assets use {tag}"));
            foreach (var group in byAsset)
            {
                var asset = group.Key;
                _usages.Add(new Button(() =>
                {
                    Selection.activeObject = asset;
                    EditorGUIUtility.PingObject(asset);
                }) { text = $"{asset.name} ({group.Count()})" });
            }
        }
    }

    /// <summary>Lets tag pickers add missing tags to the project's first registry.</summary>
    [InitializeOnLoad]
    static class TagSource
    {
        static TagSource() => AgesTagSources.Register("ages.ability",
            () => AbilityProject.Registries().SelectMany(r => r.tags.Select(t => new TagInfo { Name = t.name, Parent = t.parent, Source = r.name })),
            tag =>
            {
                var registry = AbilityProject.Registries().FirstOrDefault();
                if (registry == null)
                {
                    Debug.LogWarning("No tag registry in the project: Assets > Create > AGES > Tag Registry");
                    return;
                }
                AgesUndo.Modify(registry, "Add tag", () => registry.tags.Add(new TagRegistry.Tag { name = tag }));
                registry.NotifyChanged();
            });
    }
}
