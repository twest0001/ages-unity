// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.VehicleSetup.EditorTools
{
    /// <summary>
    /// One window for setting up a vehicle from a car or truck model: pick the model, pick a preset (pickup, box truck,
    /// bucket truck) and physics, and press Set up everything. The wheels it found are drawn in the Scene view, and each
    /// step has its own Fix button.
    /// </summary>
    [AgesCapture(520, 720)]
    public sealed class VehicleSetupWindow : AgesWindow
    {
        [SerializeField] GameObject target;
        [SerializeField] VehicleSetupOptions options = new VehicleSetupOptions();
        VisualElement _info, _stepsBox, _wheelsBox;
        ObjectField _targetField;
        Label _targetInfo;
        readonly List<VisualElement> _rows = new List<VisualElement>();
        List<WheelCandidate> _wheels = new List<WheelCandidate>();

        protected override string SystemPackage => VehicleEditorUtil.Package;
        protected override string DocsUrl => VehicleEditorUtil.Docs;
        protected override int RefreshMs => 600;

        [MenuItem("Window/AGES/Vehicle Setup/Vehicle Setup")]
        [AgesTool(VehicleEditorUtil.Package, "Vehicle Setup", Description = "One-click vehicle setup: wheels, physics preset, seats, tow and winch points, boom", Order = 0)]
        public static VehicleSetupWindow Open() => GetWindow<VehicleSetupWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Vehicle Setup");
            SceneView.duringSceneGui += Draw;
            Selection.selectionChanged += OnSelection;
        }

        void OnDisable()
        {
            SceneView.duringSceneGui -= Draw;
            Selection.selectionChanged -= OnSelection;
        }

        void OnSelection()
        {
            var go = Selection.activeGameObject;
            if (go == null || go == target || EditorUtility.IsPersistent(go)) return;
            if (go.GetComponentInChildren<Renderer>(true) == null) return;
            SetTarget(go);
        }

        /// <summary>Sets the vehicle the window works on (tests and menu commands).</summary>
        public void SetTarget(GameObject go)
        {
            target = go;
            _targetField?.SetValueWithoutNotify(go);
            Refresh();
        }

        public VehicleSetupOptions Options => options;

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            var pick = new VisualElement();
            pick.AddToClassList("ages-row");
            _targetField = new ObjectField("Vehicle") { objectType = typeof(GameObject), allowSceneObjects = true, value = target };
            _targetField.AddToClassList("ages-grow");
            _targetField.RegisterValueChangedCallback(e => { target = e.newValue as GameObject; Refresh(); });
            pick.Add(_targetField);
            pick.Add(new Button(() => { var go = Selection.activeGameObject; if (go != null) SetTarget(go); }) { text = "Use selection" });
            scroll.Add(pick);
            _targetInfo = new Label();
            _targetInfo.AddToClassList("ages-muted");
            scroll.Add(_targetInfo);

            var preset = new AgesSection("Preset", "ages.vehsetup.window.preset");
            var so = new SerializedObject(this);
            var optProp = so.FindProperty("options");
            foreach (string path in new[] { "kind", "backend", "mass", "seats", "attachPoints", "forwardIsMinusZ" })
            {
                var f = new PropertyField(optProp.FindPropertyRelative(path));
                f.Bind(so);
                f.RegisterValueChangeCallback(_ => Refresh());
                preset.Add(f);
            }
            scroll.Add(preset);

            _info = new VisualElement();
            scroll.Add(_info);
            _wheelsBox = new AgesSection("Wheels found", "ages.vehsetup.window.wheels");
            scroll.Add(_wheelsBox);
            _stepsBox = new AgesSection("Setup", "ages.vehsetup.window.steps");
            scroll.Add(_stepsBox);
        }

        protected override void OnRefresh()
        {
            if (_stepsBox == null) return;
            bool asset = target != null && EditorUtility.IsPersistent(target);
            _targetInfo.text = target == null ? "Pick a vehicle model from the scene, or add a mock-up from GameObject > AGES > Vehicle Setup."
                : asset ? "A model or prefab asset. Drag an instance into the scene to set it up."
                : $"{target.name}: {options.kind} on {(options.backend == VehicleBackend.AgesVehicles ? "AGES vehicle physics" : "wheel colliders")}.";

            foreach (var r in _rows) r.RemoveFromHierarchy();
            _rows.Clear();
            _wheels = target != null && !asset ? Existing(target) : new List<WheelCandidate>();
            var issues = new List<AgesIssue>();
            BuildWheels(asset);
            BuildSteps(asset, issues);
            Issues.Set(issues);
            SceneView.RepaintAll();
        }

        static List<WheelCandidate> Existing(GameObject go)
        {
            var list = VehicleWheelFinder.Find(go);
            VehicleWheelFinder.CheckPivots(go, list);
            return list;
        }

        void Row(VisualElement parent, VisualElement row) { parent.Add(row); _rows.Add(row); }

        void BuildWheels(bool asset)
        {
            var parent = _wheelsBox;
            if (target == null || asset) { var l = new Label("Wheels appear once a vehicle in the scene is picked."); l.AddToClassList("ages-empty"); Row(parent, l); return; }
            if (_wheels.Count == 0)
            {
                var l = new Label("No wheels found. Name the wheel meshes 'wheel' or 'tire', or tick 'Forward is minus Z' if the model faces the other way.");
                l.AddToClassList("ages-empty");
                Row(parent, l);
                return;
            }
            foreach (var w in _wheels)
            {
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.Add(new StatusChip(w.pivotOffCentre ? AgesStatus.Warn : AgesStatus.Ok, w.Label));
                var text = new Label($"{string.Join(" + ", w.nodes.ConvertAll(n => n.name))}: radius {w.radius:0.00} m, width {w.width:0.00} m ({w.how})")
                    { tooltip = w.pivotOffCentre ? "The model's pivot is not at the wheel center; setup adds a centered pivot so it spins in place." : "" };
                text.AddToClassList("ages-grow");
                row.Add(text);
                row.Add(new Button(() => { Selection.activeTransform = w.nodes[0]; EditorGUIUtility.PingObject(w.nodes[0]); }) { text = "Select" });
                Row(parent, row);
            }
        }

        void BuildSteps(bool asset, List<AgesIssue> issues)
        {
            if (target == null || asset) return;
            var steps = VehicleSetup.Steps(target, options);
            int open = 0;
            foreach (var step in steps)
            {
                bool done = step.IsDone();
                if (!done) open++;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.Add(new StatusChip(done ? AgesStatus.Ok : step.Apply == null ? AgesStatus.Error : AgesStatus.Warn, done ? "Done" : step.Apply == null ? "Needs you" : "Open"));
                var text = new Label(step.Name) { tooltip = step.Detail };
                text.AddToClassList("ages-grow");
                row.Add(text);
                if (!done && step.Apply != null)
                {
                    var s = step;
                    row.Add(new Button(() => RunStep(s)) { text = "Fix" });
                }
                Row(_stepsBox, row);
                if (!done && step.Apply == null && step.Problem != null) issues.Add(AgesIssue.Error($"{step.Name}: {step.Problem}", target));
            }
            var all = new Button(RunAll) { text = open == 0 ? "Set up again (nothing to do)" : "Set up everything" };
            all.AddToClassList("ages-primary");
            all.SetEnabled(open > 0);
            Row(_stepsBox, all);
        }

        void RunStep(VehicleSetupStep step)
        {
            options.persist = VehicleEditorUtil.Persist;
            Undo.RegisterFullObjectHierarchyUndo(target, "Set up vehicle: " + step.Name);
            try { step.Apply(); }
            catch (System.Exception e) { ShowNotification(new GUIContent(e.Message)); }
            EditorUtility.SetDirty(target);
            AssetDatabase.SaveAssets();
            Refresh();
        }

        void RunAll()
        {
            var (done, problems) = VehicleEditorUtil.SetUp(target, options);
            if (problems.Count > 0) ShowNotification(new GUIContent(problems[0]));
            else if (done.Count > 0) ShowNotification(new GUIContent("Set up: " + string.Join(", ", done)));
            Refresh();
        }

        void Draw(SceneView view)
        {
            if (target == null || Event.current.type != EventType.Repaint || _wheels == null) return;
            foreach (var w in _wheels)
            {
                Vector3 c = target.transform.TransformPoint(w.centre);
                Handles.color = w.front ? new Color(0.3f, 0.9f, 0.4f) : new Color(1f, 0.7f, 0.2f);
                Vector3 axis = target.transform.right;
                Handles.DrawWireDisc(c, axis, w.radius * target.transform.lossyScale.y);
                Handles.Label(c + Vector3.up * w.radius, w.Label);
            }
        }
    }
}
