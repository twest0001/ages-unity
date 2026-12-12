// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.ShortcutManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Move.EditorTools
{
    /// <summary>
    /// Live view of one character: mode and state, query rounds, the last tick's
    /// queries (drawn in the Scene view) and a short history of mode changes.
    /// </summary>
    [AgesCapture(1000, 760, Name = "move-motion-debugger")]
    sealed class MotionDebuggerWindow : AgesWindow, IHandleSource
    {
        const string Package = "com.twest.ages.move";
        protected override string SystemName => MoveSystem.Name;
        protected override string SystemPackage => Package;
        protected override string DocsUrl => $"Packages/{Package}/Documentation~/index.md";
        protected override int RefreshMs => 100;

        HandlePicker _picker;
        StatsPanel _state, _world;
        PlotView _plot;
        int _batchSeries, _speedSeries;
        TimelineStrip _timeline;
        MultiColumnListView _queries;
        Label _empty;
        ToolbarToggle _draw;
        readonly List<AgesQueryRecord> _rows = new List<AgesQueryRecord>();
        readonly List<AgesQueryRecord> _shownRows = new List<AgesQueryRecord>();
        readonly List<TimelineStrip.Marker> _markers = new List<TimelineStrip.Marker>();
        AgesCharacterMotor _target;
        uint _lastMode;
        long _lastTick = -1;
        string _filter = "";

        [MenuItem("Window/AGES/Movement/Motion Debugger", false, 20)]
        [AgesTool(Package, "Motion Debugger", Description = "Live character state, query rounds and queries in the Scene view.")]
        public static MotionDebuggerWindow Open()
        {
            var w = GetWindow<MotionDebuggerWindow>();
            w.minSize = new Vector2(520, 420);
            return w;
        }

        void OnEnable()
        {
            // The window header is built from this.
            titleContent = new GUIContent("Motion Debugger",
                AssetDatabase.LoadAssetAtPath<Texture2D>($"Packages/{Package}/Editor/Icons/Motor.png"));
            SceneView.duringSceneGui += DrawScene;
        }

        void OnDisable()
        {
            SceneView.duringSceneGui -= DrawScene;
            foreach (var w in AgesMotionWorld.Active) w.recordQueries = false;
        }

        protected override void BuildContent(VisualElement content)
        {
            _draw = new ToolbarToggle { text = "Draw queries", 
                value = true, tooltip = "Draw the last tick's queries in the Scene view (green used, yellow guessed wrong)." };
            Toolbar.Add(_draw);
            var pause = new ToolbarToggle { text = "Pause", tooltip = "Pause Play mode (Space)." };
            pause.RegisterValueChangedCallback(e => EditorApplication.isPaused = e.newValue);
            Toolbar.Add(pause);
            Toolbar.Add(new ToolbarButton(() => EditorApplication.Step()) { text = "Step", tooltip = "Advance one frame (.)" });

            _picker = new HandlePicker("Character", this);
            content.Add(_picker);
            _empty = new Label("No character is simulating. Enter Play mode with a Character Motor in the scene.");
            _empty.AddToClassList("ages-empty");
            _empty.AddToClassList("ages-wrap-text");
            content.Add(_empty);

            var split = new TwoPaneSplitView(0, 330, TwoPaneSplitViewOrientation.Horizontal);
            var left = new ScrollView(ScrollViewMode.Vertical);
            var state = new AgesSection("Character", "move-dbg-state");
            _state = new StatsPanel();
            state.Add(_state);
            left.Add(state);
            var world = new AgesSection("World", "move-dbg-world");
            _world = new StatsPanel();
            world.Add(_world);
            left.Add(world);
            split.Add(left);

            var right = new VisualElement();
            _plot = new PlotView { MinY = 0 };
            _plot.style.minHeight = 140;
            _plot.style.flexGrow = 0;
            _batchSeries = _plot.AddSeries("host batches", 300);
            _speedSeries = _plot.AddSeries("speed m/s", 300);
            right.Add(_plot);
            _timeline = new TimelineStrip { Interactive = false };
            right.Add(_timeline);
            var search = new ToolbarSearchField();
            search.RegisterValueChangedCallback(e => { _filter = e.newValue ?? ""; Filter(); });
            right.Add(search);
            _queries = new MultiColumnListView { fixedItemHeight = 16, showAlternatingRowBackgrounds = AlternatingRowBackground.All };
            _queries.style.flexGrow = 1;
            Column("Round", 50, r => r.round.ToString());
            Column("Kind", 90, r => Kind(r.query.kind));
            Column("Slot", 40, r => r.query.slot.ToString());
            Column("Length", 60, r => $"{(r.query.end.ToUnity() - r.query.start.ToUnity()).magnitude:F3}");
            Column("Hits", 40, r => r.result.hit_count.ToString());
            Column("First hit", 140, r => r.result.hit_count == 0 ? "" : First(r.result.hits_0));
            Column("Used", 60, r => r.discarded ? "guess" : "yes");
            _queries.itemsSource = _shownRows;
            right.Add(_queries);
            var log = new AgesSection("Library log", "move-dbg-log", false);
            var view = new LogView(MoveSystem.Name);
            view.style.height = 140;
            log.Add(view);
            right.Add(log);
            split.Add(right);
            content.Add(split);
            // Record from now on, so the first refresh already has the last tick's queries.
            foreach (var w in AgesMotionWorld.Active) w.recordQueries = true;
        }

        void Column(string title, float width, System.Func<AgesQueryRecord, string> text)
        {
            _queries.columns.Add(new Column
            {
                title = title, width = width, makeCell = () => { var l = new Label(); l.AddToClassList("ages-mono"); return l; },
                bindCell = (e, i) => ((Label)e).text = i < _shownRows.Count ? text(_shownRows[i]) : "",
            });
        }

        static string Kind(int kind)
        {
            switch (kind)
            {
                case AgesMoveH.AGES_MOVE_QUERY_SWEEP_CAPSULE: return "capsule sweep";
                case AgesMoveH.AGES_MOVE_QUERY_SWEEP_BOX: return "box sweep";
                case AgesMoveH.AGES_MOVE_QUERY_LINE: return "line";
                case AgesMoveH.AGES_MOVE_QUERY_OVERLAP: return "overlap";
                case AgesMoveH.AGES_MOVE_QUERY_NAV_PROJECT: return "navmesh";
                default: return kind.ToString();
            }
        }

        static string First(AgesMoveHit h) =>
            (h.flags & AgesMoveH.AGES_MOVE_HIT_START_PENETRATING) != 0
                ? $"inside {h.penetration_depth:F3} m"
                : $"t {h.time:F3} n.y {h.impact_normal.y:F2}";

        void Filter()
        {
            _shownRows.Clear();
            _shownRows.AddRange(_rows.Where(r => _filter.Length == 0 ||
                                                 Kind(r.query.kind).IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0));
            _queries?.RefreshItems();
        }

        // ------------------------------------------------------------------ picker

        public new string Title => "character";

        public IEnumerable<HandleItem> Items()
        {
            foreach (var w in AgesMotionWorld.Active)
                foreach (var m in w.Motors)
                    if (m.IsRegistered)
                        yield return new HandleItem { Id = m.Handle.id, Path = $"{w.name}/{m.name}" };
        }

        public bool TryFromGameObject(GameObject go, out ulong id)
        {
            var motor = go.GetComponentInParent<AgesCharacterMotor>();
            id = motor != null ? motor.Handle.id : 0;
            return id != 0;
        }

        AgesCharacterMotor Find(ulong id)
        {
            AgesCharacterMotor first = null;
            foreach (var w in AgesMotionWorld.Active)
                foreach (var m in w.Motors)
                {
                    if (!m.IsRegistered) continue;
                    if (m.Handle.id == id) return m;
                    if (first == null) first = m;
                }
            return id == 0 ? first : null;
        }

        // ------------------------------------------------------------------ refresh

        protected override void OnRefresh()
        {
            if (_picker == null) return;
            _target = Find(_picker.Value);
            if (_target != null && _picker.Value == 0) _picker.SetValue(_target.Handle.id, _target.name);
            _empty.style.display = _target == null ? DisplayStyle.Flex : DisplayStyle.None;
            if (_target == null) return;
            var world = _target.world;
            world.recordQueries = true;

            var state = _target.State;
            _state.Set("Object", _target.name);
            _state.Set("Mode", _target.Mode, AgesStatus.Ok);
            _state.Set("Position", state.position.ToUnity().ToString("F3"));
            _state.Set("Velocity", state.velocity.ToUnity().ToString("F3"));
            _state.Set("Speed", $"{_target.Velocity.magnitude:F2} m/s");
            _state.Set("Grounded", _target.IsGrounded ? "yes" : "no", _target.IsGrounded ? AgesStatus.Ok : AgesStatus.Off);
            _state.Set("Crouched", _target.IsCrouched ? "yes" : "no");
            _state.Set("Moving base", state.base_body == 0 ? "none" : BaseName(state.base_body));
            _state.Set("Tags", Tags(_target.Handle));

            _world.Set("Tick", world.Tick.ToString());
            _world.Set("Characters", world.Motors.Count.ToString());
            _world.Set("Host batches", $"{world.LastBatches} (avg {world.AverageBatches:F2}, max {world.MaxBatches})");
            _world.Set("Queries", world.LastQueries.ToString());
            if (world.TryGetStats(out var stats))
            {
                _world.Set("Rounds", $"{stats.rounds} (max {stats.max_rounds_seen} of {world.maxQueryRounds})");
                _world.Set("Guessed", stats.speculated.ToString());
                _world.Set("Corrections", stats.corrections.ToString());
            }
            _world.Set("Over budget", world.BudgetExceededTotal.ToString(), world.BudgetExceededTotal == 0 ? AgesStatus.Ok : AgesStatus.Warn);

            if (world.Tick != _lastTick)
            {
                _lastTick = world.Tick;
                _plot.Push(_batchSeries, world.LastBatches);
                _plot.Push(_speedSeries, _target.Velocity.magnitude);
                double now = world.Tick * world.TickSeconds;
                if (state.mode != _lastMode)
                {
                    _lastMode = state.mode;
                    _markers.Add(new TimelineStrip.Marker { Time = now, Label = _target.Mode });
                    if (_markers.Count > 64) _markers.RemoveAt(0);
                    _timeline.SetMarkers(_markers);
                }
                _timeline.SetRange(Mathf.Max(0, (float)now - 8f), now + 0.5);
                _rows.Clear();
                foreach (var r in world.Queries)
                    if (r.query.character.id == _target.Handle.id) _rows.Add(r);
                Filter();
                if (_draw.value) SceneView.RepaintAll();
            }
        }

        static string BaseName(ulong id)
        {
            var o = Resources.EntityIdToObject(EntityId.FromULong(id));
            return o != null ? o.name : $"#{id}";
        }

        static unsafe string Tags(AgesMoveCharacter character)
        {
            uint* ids = stackalloc uint[32];
            uint n = 0;
            var h = MoveSystem.Handle;
            if (!h.IsAttached || h.Api.character_tags(h.Context, character, ids, 32, &n) < 0) return "";
            var names = new[] { "Move.IsOnGround", "Move.IsInAir", "Move.IsFalling", "Move.IsFlying", "Move.IsNavWalking", "Move.IsCrouching",
                "Move.SkipAnimRootMotion", "Move.SkipVerticalAnimRootMotion", "Move.Dash" };
            var parts = new List<string>();
            for (int i = 0; i < n && i < 32; i++)
            {
                string found = names.FirstOrDefault(s => AgesCore.TagId(s) == ids[i]);
                parts.Add(found != null ? found.Substring(5) : $"#{ids[i]:x8}");
            }
            return string.Join("\n", parts);
        }

        void DrawScene(SceneView view)
        {
            if (_draw == null || !_draw.value || _target == null || !_target.IsRegistered) return;
            foreach (var r in _rows)
            {
                var q = r.query;
                Handles.color = r.discarded ? new Color(1f, 0.85f, 0.1f, 0.7f) : new Color(0.2f, 0.9f, 0.4f, 0.9f);
                Vector3 a = q.start.ToUnity(), b = q.end.ToUnity();
                Quaternion rot = q.rotation.ToUnity();
                if (q.kind == AgesMoveH.AGES_MOVE_QUERY_LINE) Handles.DrawAAPolyLine(2f, a, b);
                else if (q.kind == AgesMoveH.AGES_MOVE_QUERY_SWEEP_BOX)
                {
                    using (new Handles.DrawingScope(Matrix4x4.TRS(b, rot, Vector3.one)))
                        Handles.DrawWireCube(Vector3.zero, q.box_half.ToUnity() * 2f);
                    Handles.DrawLine(a, b);
                }
                else
                {
                    MotorGizmos.Capsule(b, rot * Vector3.up, rot * Vector3.right, rot * Vector3.forward, q.radius, q.half_height);
                    Handles.DrawDottedLine(a, b, 3f);
                }
                if (r.result.hit_count > 0 && q.kind != AgesMoveH.AGES_MOVE_QUERY_OVERLAP && !r.discarded)
                {
                    var h = r.result.hits_0;
                    Handles.DrawAAPolyLine(3f, h.impact_point.ToUnity(), h.impact_point.ToUnity() + h.impact_normal.ToUnity() * 0.3f);
                }
            }
        }

        [Shortcut("AGES/Movement/Pause", typeof(MotionDebuggerWindow), KeyCode.Space)]
        static void PauseShortcut() => EditorApplication.isPaused = !EditorApplication.isPaused;

        [Shortcut("AGES/Movement/Step", typeof(MotionDebuggerWindow), KeyCode.Period)]
        static void StepShortcut() => EditorApplication.Step();
    }
}
