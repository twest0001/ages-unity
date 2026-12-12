// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Props.Editor
{
    /// <summary>
    /// Tags many props at once: pick the selection or a folder of prefabs, review the guessed material, size, wind and break flags
    /// and funny names, fix what is wrong, and apply as one Undo step.
    /// </summary>
    [AgesCapture(980, 640)]
    public sealed class PropTaggerWindow : AgesWindow
    {
        [SerializeField] DefaultAsset folder;
        [SerializeField] PropNameList nameList;
        [SerializeField] int seed = 1;
        [SerializeField] bool subfolders = true;
        [SerializeField] bool giveNames = true;
        [SerializeField] bool keepNames = true;
        [SerializeField] bool applyPhysics = true;

        readonly List<PropRow> _rows = new List<PropRow>();
        MultiColumnListView _list;
        VisualElement _empty;
        Label _summary;
        string _filter = "";

        protected override string DocsUrl => PropBatch.Docs;

        [MenuItem("Window/AGES/Prop Tagger/Prop Tagger", priority = 40)]
        [AgesTool(PropBatch.Package, "Prop Tagger", Description = "Tag a selection or a folder of prefabs: weight, wind, breaking, funny names.", Order = 10)]
        public static void Open() => GetWindow<PropTaggerWindow>().Show();

        protected override void BuildContent(VisualElement content)
        {
            var source = new VisualElement();
            source.AddToClassList("ages-row");
            source.Add(new Button(UseSelection) { text = "Use selection", tooltip = "Plan the selected scene objects, prefabs and folders." });
            var folderField = new ObjectField("Folder") { objectType = typeof(DefaultAsset), value = folder };
            folderField.style.flexGrow = 1;
            folderField.RegisterValueChangedCallback(e => folder = e.newValue as DefaultAsset);
            source.Add(folderField);
            source.Add(new Toggle("Subfolders") { value = subfolders }.With(t => t.RegisterValueChangedCallback(e => subfolders = e.newValue)));
            source.Add(new Button(UseFolder) { text = "Plan folder", tooltip = "Plan every prefab in the folder." });
            content.Add(source);

            var options = new VisualElement();
            options.AddToClassList("ages-row");
            var names = new ObjectField("Name list") { objectType = typeof(PropNameList), value = nameList, tooltip = "Funny names to pick from. Empty: the built-in list." };
            names.style.flexGrow = 1;
            names.RegisterValueChangedCallback(e => nameList = e.newValue as PropNameList);
            options.Add(names);
            options.Add(new IntegerField("Seed") { value = seed, tooltip = "Same seed, same names." }.With(f => f.RegisterValueChangedCallback(e => seed = e.newValue)));
            options.Add(new Toggle("Funny names") { value = giveNames }.With(t => t.RegisterValueChangedCallback(e => giveNames = e.newValue)));
            options.Add(new Toggle("Keep names") { value = keepNames, tooltip = "Do not rename props that already have a name." }.With(t => t.RegisterValueChangedCallback(e => keepNames = e.newValue)));
            options.Add(new Toggle("Set up physics") { value = applyPhysics, tooltip = "Also add a Rigidbody, wind lift and breakable components as flagged." }.With(t => t.RegisterValueChangedCallback(e => applyPhysics = e.newValue)));
            content.Add(options);

            var bar = new Toolbar();
            AddSearch(bar, f => { _filter = f ?? ""; Fill(); }).style.flexGrow = 1;
            bar.Add(new ToolbarButton(() => { PropBatch.AssignNames(_rows, Options(keepExisting: false)); _list.RefreshItems(); }) { text = "Re-roll names" });
            bar.Add(new ToolbarButton(() => { foreach (var r in _rows) r.include = true; _list.RefreshItems(); }) { text = "All" });
            bar.Add(new ToolbarButton(() => { foreach (var r in _rows) r.include = false; _list.RefreshItems(); }) { text = "None" });
            var apply = new ToolbarButton(ApplyAll) { text = "Apply tags" };
            apply.AddToClassList("ages-primary");
            bar.Add(apply);
            content.Add(bar);

            _list = new MultiColumnListView { fixedItemHeight = 22, selectionType = SelectionType.Multiple, itemsSource = Filtered() };
            _list.style.flexGrow = 1;
            _list.columns.Add(ToggleColumn("", 28, r => r.include, (r, v) => r.include = v));
            _list.columns.Add(LabelColumn("Object", 170, r => r.label + (r.assetPath != null ? "  (prefab)" : "")));
            _list.columns.Add(EnumColumn("Material", 110, r => r.material, (r, v) => r.material = v));
            _list.columns.Add(LabelColumn("Size", 120, r => $"{r.sizeClass}  {r.size.x:0.0}×{r.size.y:0.0}×{r.size.z:0.0} m"));
            _list.columns.Add(LabelColumn("Weight", 90, r => $"{r.Mass:0.#} kg"));
            _list.columns.Add(ToggleColumn("Fixed", 50, r => r.fixedInPlace, (r, v) => r.fixedInPlace = v));
            _list.columns.Add(ToggleColumn("Wind", 50, r => r.windLiftable, (r, v) => r.windLiftable = v));
            _list.columns.Add(ToggleColumn("Break", 50, r => r.breakable, (r, v) => r.breakable = v));
            _list.columns.Add(TextColumn("Display name", 260, r => r.displayName ?? "", (r, v) => r.displayName = v));
            _list.selectionChanged += items =>
            {
                var objs = items.OfType<PropRow>().Select(r => r.sceneObject != null ? (Object)r.sceneObject : AssetDatabase.LoadAssetAtPath<GameObject>(r.assetPath)).Where(o => o != null).ToArray();
                if (objs.Length > 0) Selection.objects = objs;
            };
            content.Add(_list);

            _empty = new Label("Nothing planned yet. Select props in the scene or Project window and press Use selection, or choose a folder of prefabs and press Plan folder.");
            _empty.AddToClassList("ages-empty");
            content.Add(_empty);
            _summary = new Label();
            _summary.AddToClassList("ages-muted");
            content.Add(_summary);
            Fill();
        }

        PropBatchOptions Options(bool keepExisting = true) => new PropBatchOptions
        {
            giveNames = giveNames, keepExistingNames = keepExisting && keepNames, names = nameList, seed = seed, applyPhysics = applyPhysics
        };

        void UseSelection() => Show(PropBatch.PlanSelection());

        void UseFolder()
        {
            string path = folder != null ? AssetDatabase.GetAssetPath(folder) : null;
            if (string.IsNullOrEmpty(path) || !AssetDatabase.IsValidFolder(path))
            {
                ShowNotification(new GUIContent("Choose a folder in the Project window first."));
                return;
            }
            Show(PropBatch.PlanFolders(new[] { path }, subfolders));
        }

        void Show(List<PropRow> rows)
        {
            _rows.Clear();
            _rows.AddRange(rows);
            if (giveNames) PropBatch.AssignNames(_rows, Options());
            Fill();
        }

        void ApplyAll()
        {
            int n = PropBatch.Apply(_rows, Options());
            ShowNotification(new GUIContent($"Tagged {n} props. Undo reverts scene changes."));
            Fill();
        }

        List<PropRow> Filtered() => string.IsNullOrEmpty(_filter) ? _rows
            : _rows.Where(r => r.label.IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0 ||
                               (r.displayName ?? "").IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0).ToList();

        void Fill()
        {
            if (_list == null) return;
            _list.itemsSource = Filtered();
            _list.RefreshItems();
            _empty.style.display = _rows.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            Summarize();
        }

        void Summarize()
        {
            int included = _rows.Count(r => r.include);
            _summary.text = $"{included} of {_rows.Count} included · {_rows.Count(r => r.windLiftable && r.include)} wind-liftable · {_rows.Count(r => r.breakable && r.include)} breakable · {_rows.Count(r => !r.confident)} guessed from size only";
            Issues?.Set(_rows.Where(r => r.include && !r.confident).Take(5).Select(r =>
                AgesIssue.Info($"{r.label}: no material word in its name or materials, so wood is a default. Check it.")));
        }

        sealed class Bind<T>
        {
            public PropRow row;
            public System.Action<PropRow, T> set;
        }

        Column LabelColumn(string title, float width, System.Func<PropRow, string> text) => new Column
        {
            title = title, width = width, makeCell = () => new Label(),
            bindCell = (e, i) => { var r = (_list.itemsSource[i] as PropRow); if (r != null) ((Label)e).text = text(r); }
        };

        Column ToggleColumn(string title, float width, System.Func<PropRow, bool> get, System.Action<PropRow, bool> set) => new Column
        {
            title = title, width = width, makeCell = () => new Toggle(),
            bindCell = (e, i) =>
            {
                var r = (PropRow)_list.itemsSource[i]; var t = (Toggle)e;
                t.UnregisterCallback<ChangeEvent<bool>>(OnToggle);
                t.SetValueWithoutNotify(get(r)); t.userData = new Bind<bool> { row = r, set = set };
                t.RegisterCallback<ChangeEvent<bool>>(OnToggle);
            }
        };

        void OnToggle(ChangeEvent<bool> e)
        {
            if (((VisualElement)e.target).userData is Bind<bool> b) { b.set(b.row, e.newValue); UpdateSummary(); }
        }

        void UpdateSummary() { if (_list != null) Summarize(); }

        Column EnumColumn(string title, float width, System.Func<PropRow, PropMaterialKind> get, System.Action<PropRow, PropMaterialKind> set) => new Column
        {
            title = title, width = width, makeCell = () => new EnumField(PropMaterialKind.Wood),
            bindCell = (e, i) =>
            {
                var r = (PropRow)_list.itemsSource[i]; var f = (EnumField)e;
                f.UnregisterCallback<ChangeEvent<System.Enum>>(OnEnum);
                f.SetValueWithoutNotify(get(r)); f.userData = new Bind<PropMaterialKind> { row = r, set = set };
                f.RegisterCallback<ChangeEvent<System.Enum>>(OnEnum);
            }
        };

        void OnEnum(ChangeEvent<System.Enum> e)
        {
            if (((VisualElement)e.target).userData is Bind<PropMaterialKind> b) { b.set(b.row, (PropMaterialKind)e.newValue); b.row.confident = true; UpdateSummary(); }
        }

        Column TextColumn(string title, float width, System.Func<PropRow, string> get, System.Action<PropRow, string> set) => new Column
        {
            title = title, width = width, makeCell = () => new TextField { isDelayed = true },
            bindCell = (e, i) =>
            {
                var r = (PropRow)_list.itemsSource[i]; var f = (TextField)e;
                f.UnregisterCallback<ChangeEvent<string>>(OnText);
                f.SetValueWithoutNotify(get(r)); f.userData = new Bind<string> { row = r, set = set };
                f.RegisterCallback<ChangeEvent<string>>(OnText);
            }
        };

        void OnText(ChangeEvent<string> e)
        {
            if (((VisualElement)e.target).userData is Bind<string> b) b.set(b.row, e.newValue);
        }

        protected override string StatusText() => $"{_rows.Count} planned · {base.StatusText()}";

        internal List<PropRow> RowsForTest => _rows;
    }

    static class ElementExtensions
    {
        public static T With<T>(this T element, System.Action<T> configure) where T : VisualElement { configure(element); return element; }
    }
}
