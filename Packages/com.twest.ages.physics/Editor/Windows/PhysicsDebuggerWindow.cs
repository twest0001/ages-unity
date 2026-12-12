// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    /// <summary>Live view of the AGES physics world: stats, bodies, contacts, joints and events.</summary>
    [AgesCapture(960, 680, Name = "phys-debugger")]
    public sealed class PhysicsDebuggerWindow : AgesWindow
    {
        enum Tab { Bodies, Contacts, Joints, Events }

        struct Row { public string name, kind, state, a, b; public Object target; }

        protected override string SystemName => PhysSystem.Name;
        protected override string SystemPackage => PhysSystem.Package;
        protected override string DocsUrl => PhysicsStyles.Docs;
        protected override int RefreshMs => 200;

        const int EventCapacity = 400;

        [SerializeField] Tab _tab;
        string _filter = "";
        AgesPhysicsWorld _world;
        readonly List<Row> _rows = new List<Row>();
        readonly List<Row> _events = new List<Row>();
        StatsPanel _stats;
        PlotView _plot;
        MultiColumnListView _list;
        Label _empty;
        ToolbarToggle _pause;
        Button _step;
        uint _plotted;
        readonly List<ToolbarToggle> _tabs = new List<ToolbarToggle>();

        [MenuItem("Window/AGES/Physics/Physics Debugger")]
        [AgesTool("com.twest.ages.physics", "Physics Debugger", Description = "Bodies, contacts, joints and events of the AGES physics world")]
        public static void Open()
        {
            var window = GetWindow<PhysicsDebuggerWindow>();
            window.minSize = new Vector2(620, 420);
        }

        void OnEnable() => titleContent = new GUIContent("Physics Debugger",
            AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.physics/Editor/Icons/Debugger.png"));

        void OnDisable() => Watch(null);

        protected override void BuildContent(VisualElement content)
        {
            PhysicsStyles.Apply(content);
            _tabs.Clear();

            _pause = new ToolbarToggle { text = "Pause physics", tooltip = "Stop stepping this world; the rest of the game keeps running" };
            _pause.RegisterValueChangedCallback(e => { if (_world != null) _world.autoSimulate = !e.newValue; });
            Toolbar.Add(_pause);
            _step = new Button(Step) { text = "Step", tooltip = "Advance this world by one fixed step" };
            Toolbar.Add(_step);

            var toggles = new VisualElement();
            toggles.AddToClassList("ages-phys-row");
            toggles.Add(DrawToggle("All shapes", PhysicsDraw.AllShapes, v => PhysicsDraw.AllShapes = v));
            toggles.Add(DrawToggle("Contacts", PhysicsDraw.Contacts, v => PhysicsDraw.Contacts = v));
            toggles.Add(DrawToggle("Islands", PhysicsDraw.Islands, v => PhysicsDraw.Islands = v));
            toggles.Add(DrawToggle("Joints", PhysicsDraw.Joints, v => PhysicsDraw.Joints = v));
            content.Add(toggles);

            _empty = new Label("No AGES physics world is running. Enter Play mode with an AGES Physics World in the scene " +
                               "(GameObject > AGES > Physics).");
            _empty.AddToClassList("ages-phys-empty");
            content.Add(_empty);

            var top = new VisualElement();
            top.AddToClassList("ages-phys-row");
            _stats = new StatsPanel();
            _stats.AddToClassList("ages-phys-stats");
            top.Add(_stats);
            _plot = new PlotView { Unit = "ms", MinY = 0 };
            _plot.AddToClassList("ages-phys-plot");
            _plot.AddSeries("step");
            _plot.AddSeries("collide");
            _plot.AddSeries("solve");
            top.Add(_plot);
            content.Add(top);

            var bar = new Toolbar();
            foreach (Tab tab in System.Enum.GetValues(typeof(Tab)))
            {
                var toggle = new ToolbarToggle { text = tab.ToString(), value = tab == _tab };
                var captured = tab;
                toggle.RegisterValueChangedCallback(e =>
                {
                    if (e.newValue) Show(captured);
                    else if (captured == _tab) toggle.SetValueWithoutNotify(true);
                });
                _tabs.Add(toggle);
                bar.Add(toggle);
            }
            bar.Add(new ToolbarSpacer { style = { flexGrow = 1 } });
            AddSearch(bar, text => { _filter = text; Refresh(); });
            content.Add(bar);

            _list = new MultiColumnListView { fixedItemHeight = 18, selectionType = SelectionType.Single, itemsSource = _rows };
            _list.AddToClassList("ages-phys-list");
            Column("name", 220, r => r.name);
            Column("kind", 110, r => r.kind);
            Column("state", 110, r => r.state);
            Column("a", 100, r => r.a);
            Column("b", 100, r => r.b);
            _list.selectionChanged += _ =>
            {
                if (_list.selectedIndex < 0 || _list.selectedIndex >= _rows.Count) return;
                var target = _rows[_list.selectedIndex].target;
                if (target == null) return;
                Selection.activeObject = target is Component c ? c.gameObject : target;
                if (SceneView.lastActiveSceneView != null) SceneView.lastActiveSceneView.FrameSelected();
            };
            content.Add(_list);
            Titles();
        }

        static Toggle DrawToggle(string text, bool value, System.Action<bool> changed)
        {
            var toggle = new Toggle { text = text, value = value, tooltip = "Draw in the Scene view" };
            toggle.RegisterValueChangedCallback(e => changed(e.newValue));
            return toggle;
        }

        void Column(string name, float width, System.Func<Row, string> text) => _list.columns.Add(new Column
        {
            name = name,
            width = width,
            makeCell = () => new Label(),
            bindCell = (e, i) => ((Label)e).text = i < _rows.Count ? text(_rows[i]) : "",
        });

        void Titles()
        {
            string[] t = _tab == Tab.Bodies ? new[] { "Body", "Type", "State", "Mass (kg)", "Speed (m/s)" }
                : _tab == Tab.Contacts ? new[] { "Body A", "Body B", "Points", "Impulse (N·s)", "Separation (m)" }
                : _tab == Tab.Joints ? new[] { "Joint", "Preset", "State", "Force (N·s)", "Torque (N·m·s)" }
                : new[] { "Event", "Body A", "Body B", "Step", "Impulse (N·s)" };
            for (int i = 0; i < t.Length; i++) _list.columns[i].title = t[i];
        }

        void Show(Tab tab)
        {
            _tab = tab;
            for (int i = 0; i < _tabs.Count; i++) _tabs[i].SetValueWithoutNotify(i == (int)tab);
            Titles();
            Refresh();
        }

        void Step()
        {
            if (_world == null || !_world.IsBuilt) return;
            _pause.value = true;
            _world.Simulate(Time.fixedDeltaTime);
            Refresh();
            SceneView.RepaintAll();
        }

        void Watch(AgesPhysicsWorld world)
        {
            if (ReferenceEquals(world, _world)) return;
            if (!ReferenceEquals(_world, null)) _world.onEvent -= OnEvent;
            _world = world;
            _events.Clear();
            _plot?.ClearData();
            if (_world != null)
            {
                _world.onEvent += OnEvent;
                _pause?.SetValueWithoutNotify(!_world.autoSimulate);
            }
        }

        void OnEvent(AgesPhysEvent e)
        {
            string[] names = { "?", "Contact begin", "Contact end", "Probe enter", "Probe exit", "Joint broken", "Joint violation", "Sleep", "Wake" };
            _events.Insert(0, new Row
            {
                name = e.kind > 0 && e.kind < names.Length ? names[e.kind] : e.kind.ToString(),
                kind = NameOf(e.body0), state = NameOf(e.body1), a = e.step.ToString(), b = e.impulse.ToString("0.###"),
                target = _world.Find(e.body0),
            });
            if (_events.Count > EventCapacity) _events.RemoveRange(EventCapacity, _events.Count - EventCapacity);
        }

        string NameOf(AgesPhysBody body)
        {
            if (body.id == 0) return "—";
            var c = _world.Find(body);
            return c != null ? c.name : "(mirrored)";
        }

        protected override void OnRefresh()
        {
            var world = AgesPhysicsWorld.Default;
            Watch(world != null && world.IsBuilt ? world : null);
            bool running = _world != null;
            _empty.style.display = running ? DisplayStyle.None : DisplayStyle.Flex;
            _pause.SetEnabled(running);
            _step.SetEnabled(running);
            _rows.Clear();
            if (running)
            {
                var s = _world.Stats();
                _stats.Set("Bodies", $"{s.bodies_dynamic} dynamic · {s.bodies_kinematic} kinematic · {s.bodies_static} static");
                _stats.Set("Awake", s.bodies_awake.ToString());
                _stats.Set("Joints", s.joints.ToString());
                _stats.Set("Islands", s.islands.ToString());
                _stats.Set("Contacts", $"{s.contact_pairs} pairs · {s.contact_points} points");
                _stats.Set("Step", $"{_world.LastStepMilliseconds:0.00} ms");
                _stats.Set("Library time", $"{s.time_total_ns / 1e6:0.00} ms");
                if (_world.StepCount != _plotted)
                {
                    _plotted = _world.StepCount;
                    _plot.Push(0, (float)_world.LastStepMilliseconds);
                    _plot.Push(1, (float)((s.time_broadphase_ns + s.time_narrowphase_ns) / 1e6));
                    _plot.Push(2, (float)(s.time_solve_ns / 1e6));
                }
                Fill();
            }
            else
            {
                _stats.ClearRows();
                _stats.Set("World", "not running");
            }
            _list.RefreshItems();
        }

        void Fill()
        {
            switch (_tab)
            {
                case Tab.Bodies:
                    foreach (var record in _world.Records)
                    {
                        Component c = record.Body != null ? record.Body : record.ShapeOwner(0);
                        string name = c != null ? c.name : "(mirrored)";
                        if (!Matches(name)) continue;
                        string state = "pending", mass = "—", speed = "—";
                        if (_world.TryGetState(record, out var bs))
                        {
                            state = (bs.flags & AgesPhysH.AGES_PHYS_STATE_SLEEPING) != 0 ? "asleep" : "awake";
                            speed = bs.linear_velocity.ToUnity().magnitude.ToString("0.00");
                        }
                        if (record.Dynamic && _world.TryGetInfo(record, out var info)) mass = info.mass.ToString("0.##");
                        string type = record.Type == AgesPhysH.AGES_PHYS_BODY_DYNAMIC ? "dynamic"
                            : record.Type == AgesPhysH.AGES_PHYS_BODY_KINEMATIC ? "kinematic" : "static";
                        _rows.Add(new Row { name = name, kind = type, state = state, a = mass, b = speed, target = c });
                    }
                    break;
                case Tab.Contacts:
                    foreach (var c in _world.Contacts())
                    {
                        string a = NameOf(c.body0), b = NameOf(c.body1);
                        if (!Matches(a) && !Matches(b)) continue;
                        _rows.Add(new Row { name = a, kind = b, state = c.point_count.ToString(), a = c.impulse.ToString("0.###"),
                            b = c.separation.ToString("0.0000"), target = _world.Find(c.body0) });
                    }
                    break;
                case Tab.Joints:
                    foreach (var j in _world.Joints)
                    {
                        if (j == null || !Matches(j.name)) continue;
                        string state = "pending", force = "—", torque = "—";
                        if (j.IsBroken) state = "broken";
                        else if (_world.TryGetJointState(j, out var js))
                        {
                            state = (js.flags & AgesPhysH.AGES_PHYS_JOINT_STATE_BROKEN) != 0 ? "broken"
                                : (js.flags & AgesPhysH.AGES_PHYS_JOINT_STATE_SLEEPING) != 0 ? "asleep" : "active";
                            force = js.linear_impulse.ToUnity().magnitude.ToString("0.###");
                            torque = js.angular_impulse.ToUnity().magnitude.ToString("0.###");
                        }
                        _rows.Add(new Row { name = j.name, kind = j.preset.ToString(), state = state, a = force, b = torque, target = j });
                    }
                    break;
                default:
                    foreach (var e in _events)
                        if (Matches(e.name) || Matches(e.kind) || Matches(e.state)) _rows.Add(e);
                    break;
            }
        }

        bool Matches(string text) => string.IsNullOrEmpty(_filter) || text.IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0;
    }
}
