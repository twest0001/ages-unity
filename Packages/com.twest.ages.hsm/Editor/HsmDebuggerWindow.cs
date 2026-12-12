// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Hsm.EditorTools
{
    /// <summary>
    /// Live active paths: the selected GameObjects that have a StateMachineRunner
    /// (while "Follow selection" is on), or else every instance of the running schedulers.
    /// Paths are described lazily as rows scroll into view.
    /// </summary>
    [AgesCapture(860, 540, Name = "hsm-debugger")]
    public sealed class HsmDebuggerWindow : AgesWindow
    {
        const int Page = 20;
        const int MaxSearched = 5000;

        struct Entry
        {
            public int Index;
            public ulong Id;
            public StateMachineRunner Runner;
        }

        [SerializeField] bool followSelection = true;
        [SerializeField] string search = "";

        readonly List<Entry> _entries = new List<Entry>();
        StatsPanel _stats;
        ListView _list;
        Label _empty;

        protected override string SystemName => "hsm";
        protected override string SystemPackage => "com.twest.ages.hsm";
        protected override string DocsUrl => "Packages/com.twest.ages.hsm/README.md";
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/State Machines/State Machine Debugger")]
        [AgesTool("com.twest.ages.hsm", "State Machine Debugger",
                  Description = "Active state paths of running state machines, live in Play mode")]
        public static HsmDebuggerWindow Open() => GetWindow<HsmDebuggerWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("State Machines",
                AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.hsm/Editor/Icons/StateMachineRunner.png"));
            Selection.selectionChanged += Refresh;
        }

        void OnDisable() => Selection.selectionChanged -= Refresh;

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, s => { search = s ?? ""; Refresh(); }).SetValueWithoutNotify(search);
            var follow = new ToolbarToggleButton("Follow selection", followSelection,
                "List the selected GameObjects' runners instead of every instance");
            follow.Changed += on => { followSelection = on; Refresh(); };
            Toolbar.Add(follow);

            _stats = new StatsPanel();
            content.Add(_stats);

            _empty = new Label();
            _empty.AddToClassList("ages-empty");
            content.Add(_empty);

            _list = new ListView
            {
                itemsSource = _entries,
                fixedItemHeight = 18,
                selectionType = SelectionType.Single,
                makeItem = () =>
                {
                    var row = new Label();
                    row.AddToClassList("ages-mono");
                    row.AddToClassList("ages-ellipsis");
                    return row;
                },
                bindItem = (e, i) => ((Label)e).text = i < _entries.Count ? Line(_entries[i]) : "",
            };
            _list.AddToClassList("ages-grow");
            _list.selectionChanged += picked =>
            {
                var entry = picked.OfType<Entry>().FirstOrDefault();
                if (entry.Runner == null) return;
                EditorGUIUtility.PingObject(entry.Runner.gameObject);
            };
            content.Add(_list);

            var log = new AgesSection("Log", "ages.hsm.debugger.log", open: false);
            log.Add(new LogView("hsm"));
            content.Add(log);
        }

        static string Line(Entry e) => e.Runner != null
            ? $"{e.Runner.name}: {e.Runner.ActivePath}"
            : $"{e.Index}: {HsmSystem.Describe(new AgesHsmInstance { id = e.Id })}";

        protected override void OnRefresh()
        {
            _entries.Clear();
            bool attached = HsmSystem.Handle.IsAttached;
            int total = 0;
            foreach (var scheduler in HsmScheduler.Live) total += scheduler.Instances.Count;

            int selected = 0;
            if (attached && followSelection)
                foreach (var go in Selection.gameObjects)
                    if (go.TryGetComponent(out StateMachineRunner runner))
                    {
                        selected++;
                        _entries.Add(new Entry { Index = selected - 1, Id = runner.Instance.id, Runner = runner });
                    }

            int searched = 0;
            if (attached && selected == 0)
            {
                int index = 0;
                foreach (var scheduler in HsmScheduler.Live)
                    foreach (ulong id in scheduler.Instances)
                    {
                        var e = new Entry { Index = index++, Id = id };
                        if (search.Length > 0)
                        {
                            if (searched++ >= MaxSearched) continue;
                            if (Line(e).IndexOf(search, System.StringComparison.OrdinalIgnoreCase) < 0) continue;
                        }
                        _entries.Add(e);
                    }
            }
            else if (search.Length > 0)
                _entries.RemoveAll(e => Line(e).IndexOf(search, System.StringComparison.OrdinalIgnoreCase) < 0);

            if (_stats != null)
            {
                _stats.Set("Instances", total.ToString(), attached && total > 0 ? AgesStatus.Ok : (AgesStatus?)null);
                _stats.Set("Schedulers", HsmScheduler.Live.Count.ToString());
                _stats.Set("Generation", attached ? HsmSystem.Handle.Generation.ToString() : "-");
                _stats.Set("Showing", selected > 0 ? $"{_entries.Count} selected"
                    : searched > MaxSearched ? $"{_entries.Count} (searched first {MaxSearched})"
                    : _entries.Count.ToString());
            }
            if (_empty != null)
            {
                _empty.text = !attached ? "The hsm library is not loaded."
                    : total == 0 ? "No running state machines. Enter Play mode."
                    : _entries.Count == 0 ? "Nothing matches the search." : "";
                _empty.style.display = _empty.text.Length > 0 ? DisplayStyle.Flex : DisplayStyle.None;
                if (_list != null) _list.style.display = _empty.text.Length > 0 ? DisplayStyle.None : DisplayStyle.Flex;
            }
            _list?.RefreshItems();
        }

        /// <summary>Plain-text view for tests and logs: the selected runners, else one page of instances.</summary>
        public string Snapshot(int first)
        {
            if (!HsmSystem.Handle.IsAttached) return "The hsm library is not loaded.";
            var s = new StringBuilder();
            foreach (var go in Selection.gameObjects)
                if (go.TryGetComponent(out StateMachineRunner runner))
                    s.AppendLine($"{go.name}: {runner.ActivePath}");
            if (s.Length > 0) return s.ToString();

            int index = 0, shown = 0, total = 0;
            foreach (var scheduler in HsmScheduler.Live)
            {
                total += scheduler.Instances.Count;
                foreach (ulong id in scheduler.Instances)
                {
                    if (index++ < first || shown >= Page) continue;
                    shown++;
                    s.AppendLine($"{index - 1}: {HsmSystem.Describe(new AgesHsmInstance { id = id })}");
                }
            }
            return $"{total} instances, generation {HsmSystem.Handle.Generation}\n{s}";
        }
    }
}
