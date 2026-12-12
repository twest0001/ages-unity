// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.SmartObjects.EditorTools
{
    /// <summary>
    /// Every slot of every live world: state and claimer. Click a row to select its
    /// object; "Draw in Scene view" colours the slots with the AGES status colours
    /// (green free, yellow claimed, blue in use).
    /// </summary>
    [AgesCapture(860, 540, Name = "smart-object-debugger")]
    public sealed class SmartObjectDebuggerWindow : AgesWindow
    {
        public struct Row
        {
            public SmartObject Object;
            public uint Slot;
            public AgesSobjSlotInfo Info;
        }

        enum Filter { All, Free, Claimed, InUse }

        // The dark theme's --ages-ok / --ages-warn / --ages-busy, for Handles (which cannot read USS).
        static readonly Color FreeColor = new Color32(0x5c, 0xc4, 0x6a, 0xff);
        static readonly Color ClaimedColor = new Color32(0xe8, 0xb3, 0x3c, 0xff);
        static readonly Color InUseColor = new Color32(0x4e, 0xa3, 0xff, 0xff);

        [SerializeField] Filter filter;
        [SerializeField] bool drawInScene = true;
        [SerializeField] string search = "";

        readonly List<Row> _rows = new List<Row>();
        MultiColumnListView _list;
        StatsPanel _stats;
        Label _empty;

        public IReadOnlyList<Row> Rows => _rows;

        protected override string SystemName => "sobj";
        protected override string SystemPackage => "com.twest.ages.smartobjects";
        protected override string DocsUrl => "Packages/com.twest.ages.smartobjects/README.md";
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Smart Objects/Smart Object Debugger")]
        [AgesTool("com.twest.ages.smartobjects", "Smart Object Debugger",
                  Description = "Every slot of every live smart object world, with state and claimer")]
        public static SmartObjectDebuggerWindow Open() => GetWindow<SmartObjectDebuggerWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Smart Objects",
                AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.smartobjects/Editor/Icons/SmartObject.png"));
            SceneView.duringSceneGui += DrawSlots;
        }

        void OnDisable() => SceneView.duringSceneGui -= DrawSlots;

        protected override void BuildContent(VisualElement content)
        {
            var show = new EnumField(filter) { tooltip = "Show only slots in this state", style = { width = 80 } };
            show.RegisterValueChangedCallback(e => { filter = (Filter)e.newValue; Refresh(); });
            Toolbar.Add(show);
            var draw = new ToolbarToggleButton("Draw in Scene view", drawInScene,
                "Draw each listed slot in the Scene view: green free, yellow claimed, blue in use");
            draw.Changed += on => { drawInScene = on; SceneView.RepaintAll(); };
            Toolbar.Add(draw);
            AddSearch(Toolbar, s => { search = s ?? ""; Refresh(); }).SetValueWithoutNotify(search);

            _stats = new StatsPanel();
            content.Add(_stats);

            _empty = new Label();
            _empty.AddToClassList("ages-empty");
            content.Add(_empty);

            _list = new MultiColumnListView { itemsSource = _rows, fixedItemHeight = 18 };
            _list.AddToClassList("ages-grow");
            Column("Object", 160, i => _rows[i].Object != null ? _rows[i].Object.name : "(destroyed)");
            Column("Slot", 40, i => _rows[i].Slot.ToString());
            Column("State", 70, i => SmartObjectEditor.StateName(_rows[i].Info.state));
            Column("Claimer", 70, i => _rows[i].Info.claimer == 0 ? "" : _rows[i].Info.claimer.ToString());
            Column("Enabled", 60, i => _rows[i].Info.enabled != 0 ? "yes" : "no");
            _list.selectionChanged += picked =>
            {
                var row = picked.OfType<Row>().FirstOrDefault();
                if (row.Object == null) return;
                Selection.activeGameObject = row.Object.gameObject;
                EditorGUIUtility.PingObject(row.Object.gameObject);
            };
            content.Add(_list);

            var log = new AgesSection("Log", "ages.sobj.debugger.log", open: false);
            log.Add(new LogView("sobj"));
            content.Add(log);
        }

        void Column(string title, float width, System.Func<int, string> text) =>
            _list.columns.Add(new Column
            {
                title = title,
                width = width,
                stretchable = title == "Object",
                makeCell = () =>
                {
                    var cell = new Label();
                    cell.AddToClassList("ages-ellipsis");
                    return cell;
                },
                bindCell = (element, i) => ((Label)element).text = i < _rows.Count ? text(i) : "",
            });

        protected override void OnRefresh()
        {
            _rows.Clear();
            int free = 0, claimed = 0, inUse = 0, worlds = 0;
            bool attached = Sobj.Handle.IsAttached;
            if (attached)
                foreach (var world in SmartObjectWorld.Live)
                {
                    if (world == null || !world.IsCreated) continue;
                    worlds++;
                    foreach (var o in world.Objects)
                    {
                        if (o == null || o.template == null) continue;
                        bool nameMatches = search.Length == 0 ||
                                           o.name.IndexOf(search, System.StringComparison.OrdinalIgnoreCase) >= 0;
                        for (uint slot = 0; slot < o.template.slots.Count; slot++)
                        {
                            if (!world.TryGetSlot(o.Handle, slot, out var info)) continue;
                            if (info.state == AgesSobjH.AGES_SOBJ_SLOT_FREE) free++;
                            else if (info.state == AgesSobjH.AGES_SOBJ_SLOT_CLAIMED) claimed++;
                            else inUse++;
                            bool wanted = filter == Filter.All ||
                                          (filter == Filter.Free && info.state == AgesSobjH.AGES_SOBJ_SLOT_FREE) ||
                                          (filter == Filter.Claimed && info.state == AgesSobjH.AGES_SOBJ_SLOT_CLAIMED) ||
                                          (filter == Filter.InUse && info.state == AgesSobjH.AGES_SOBJ_SLOT_IN_USE);
                            if (wanted && nameMatches) _rows.Add(new Row { Object = o, Slot = slot, Info = info });
                        }
                    }
                }

            if (_stats != null)
            {
                _stats.Set("Worlds", worlds.ToString(), worlds > 0 ? AgesStatus.Ok : (AgesStatus?)null);
                _stats.Set("Free", free.ToString(), free > 0 ? AgesStatus.Ok : (AgesStatus?)null);
                _stats.Set("Claimed", claimed.ToString(), claimed > 0 ? AgesStatus.Warn : (AgesStatus?)null);
                _stats.Set("In use", inUse.ToString());
                _stats.Set("Listed", _rows.Count.ToString());
            }
            if (_empty != null)
            {
                _empty.text = !attached ? "The smart objects library is not loaded."
                    : worlds == 0 ? "No live smart object world. Enter Play mode."
                    : _rows.Count == 0 ? "No slots match the filter." : "";
                _empty.style.display = _empty.text.Length > 0 ? DisplayStyle.Flex : DisplayStyle.None;
                if (_list != null) _list.style.display = _empty.text.Length > 0 ? DisplayStyle.None : DisplayStyle.Flex;
            }
            _list?.RefreshItems();
            if (drawInScene && worlds > 0) SceneView.RepaintAll();
        }

        void DrawSlots(SceneView view)
        {
            if (!drawInScene) return;
            var old = Handles.color;
            foreach (var row in _rows)
            {
                Handles.color = row.Info.state == AgesSobjH.AGES_SOBJ_SLOT_FREE ? FreeColor
                    : row.Info.state == AgesSobjH.AGES_SOBJ_SLOT_CLAIMED ? ClaimedColor : InUseColor;
                var p = row.Info.world.pos;
                Handles.DrawWireDisc(new Vector3(p.x, p.y, p.z), Vector3.up, 0.35f);
            }
            Handles.color = old;
        }
    }
}
