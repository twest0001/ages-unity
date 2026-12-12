// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Anim.EditorTools
{
    /// <summary>Live state of the animation world: characters, player layers, frame cost.</summary>
    [AgesCapture(900, 560, Name = "anim-debugger")]
    public sealed class AgesAnimationDebugger : AgesWindow
    {
        protected override string SystemName => "anim";
        protected override string SystemPackage => "com.twest.ages.anim";
        protected override string DocsUrl => "Packages/com.twest.ages.anim/README.md";
        protected override int RefreshMs => 100;

        readonly List<AgesCharacter> _rows = new List<AgesCharacter>();
        readonly AgesAnimSlotState[] _slots = new AgesAnimSlotState[4];
        MultiColumnListView _list;
        StatsPanel _stats;
        PlotView _plot;
        Label _detail;
        string _filter = "";
        bool _pinned;
        AgesCharacter _selected;

        [MenuItem("Window/AGES/Animation Core/Animation Debugger", priority = 2200)]
        [AgesTool("com.twest.ages.anim", "Animation Debugger", Description = "Live characters, layers and frame cost.", Order = 50)]
        public static void Open() => GetWindow<AgesAnimationDebugger>("Animation Debugger");

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, text => { _filter = text; Refresh(); });
            var pin = new ToolbarToggle { text = "Pin", tooltip = "Keep the current character when the Hierarchy selection changes." };
            pin.RegisterValueChangedCallback(e => _pinned = e.newValue);
            Toolbar.Add(pin);

            var split = new TwoPaneSplitView(0, 340, TwoPaneSplitViewOrientation.Horizontal) { viewDataKey = "ages-anim-debugger" };
            content.Add(split);
            var columns = new Columns
            {
                Column("name", "Character", 160, i => _rows[i].name),
                Column("kind", "Source", 90, i => _rows[i] is AgesAnimator ? "Player" : _rows[i].PoseFromTransforms ? "Mecanim" : "Native"),
                Column("bones", "Bones", 60, i => _rows[i].skeleton.BoneCount.ToString()),
            };
            _list = new MultiColumnListView(columns) { itemsSource = _rows, fixedItemHeight = 18 };
            _list.selectionChanged += s => { _selected = s.FirstOrDefault() as AgesCharacter; Refresh(); };
            split.Add(_list);

            var right = new ScrollView();
            _stats = new StatsPanel();
            right.Add(_stats);
            _plot = new PlotView();
            _plot.style.height = 120;
            _plot.Unit = " ms";
            _plot.AddSeries("frame");
            right.Add(_plot);
            _detail = new Label();
            _detail.AddToClassList("ages-mono");
            _detail.style.whiteSpace = WhiteSpace.Pre;
            right.Add(_detail);
            split.Add(right);
        }

        static Column Column(string id, string title, float width, System.Func<int, string> text) => new Column
        {
            name = id, title = title, width = width,
            makeCell = () => new Label(),
            bindCell = (e, i) => ((Label)e).text = text(i),
        };

        protected override void OnRefresh()
        {
            if (_list == null) return;
            var world = Application.isPlaying ? FindAnyObjectByType<AgesAnimationWorld>() : null;
            _rows.Clear();
            if (world != null)
                _rows.AddRange(world.Characters.Where(c => c != null &&
                    (_filter.Length == 0 || c.name.IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0)));
            _list.RefreshItems();
            if (!_pinned && Selection.activeGameObject != null && Selection.activeGameObject.TryGetComponent(out AgesCharacter picked))
                _selected = picked;

            _stats.Set("Characters", _rows.Count.ToString());
            _stats.Set("Frame (main thread)", world != null ? $"{world.LastFrameMilliseconds:F2} ms" : "—");
            if (world != null && !EditorApplication.isPaused) _plot.Push(0, (float)world.LastFrameMilliseconds);

            if (world == null) _detail.text = "Enter Play mode to see live characters.\nAdd one: Component > AGES > Animation.";
            else if (_selected == null) _detail.text = "Select a character.";
            else _detail.text = Describe(_selected);
        }

        string Describe(AgesCharacter c)
        {
            var text = new System.Text.StringBuilder($"{c.name}  ·  {c.skeleton.name} ({c.skeleton.BoneCount} bones)\n");
            if (c is AgesAnimator a && a.IsRegistered)
            {
                for (int layer = 0; layer < a.layers; layer++)
                {
                    int n = a.GetSlots(layer, _slots);
                    for (int s = 0; s < n; s++)
                    {
                        if (_slots[s].clip == 0) continue;
                        string clip = a.preload.Append(a.startClip).FirstOrDefault(x => x != null && x.Id == _slots[s].clip)?.name
                                      ?? _slots[s].clip.ToString("x16");
                        text.Append($"layer {layer} slot {s}  {clip,-28} t {_slots[s].time,6:F2}  rate {_slots[s].rate,5:F2}  weight {_slots[s].weight:F2}\n");
                    }
                }
                text.Append($"root motion {a.DeltaPosition.x:F4} {a.DeltaPosition.y:F4} {a.DeltaPosition.z:F4} m");
            }
            return text.ToString();
        }
    }
}
