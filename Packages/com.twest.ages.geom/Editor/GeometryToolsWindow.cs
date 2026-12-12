// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.ShortcutManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Geometry.EditorTools
{
    /// <summary>
    /// Mesh operations on the selection: pick an operation, run it (as a cancellable job),
    /// look at the result, keep it and chain more, then apply it with Undo or save it.
    /// </summary>
    [AgesCapture(980, 760, Name = "geom-tools")]
    public sealed class GeometryToolsWindow : AgesWindow
    {
        internal enum Op
        {
            Boolean, SelfUnion, PlaneCut, FillHoles, Weld, Orient, ConvexHull, Simplify, Remesh, Normals, Tangents,
            Unwrap, Pack, LightmapUvs, VoxelWrap, Offset,
        }

        static readonly (string group, Op op, string label, string help)[] Ops =
        {
            ("Solid", Op.Boolean, "Boolean", "Union, difference or intersection with a second mesh, placed as in the scene."),
            ("Solid", Op.PlaneCut, "Plane Cut", "Cut along a plane and cap it. Drag the plane in the Scene view."),
            ("Solid", Op.SelfUnion, "Self Union", "Merge a mesh's overlapping parts into one surface."),
            ("Solid", Op.FillHoles, "Fill Holes", "Close open boundary loops."),
            ("Solid", Op.Weld, "Weld", "Join open edges that coincide."),
            ("Solid", Op.Orient, "Orient", "Make triangles face the same way, outward."),
            ("Solid", Op.ConvexHull, "Convex Hull", "The convex shape around the mesh, e.g. for a collider."),
            ("Surface", Op.Simplify, "Simplify", "Fewer triangles with as little change in shape as possible."),
            ("Surface", Op.Remesh, "Remesh", "Evenly sized triangles of a chosen edge length."),
            ("Surface", Op.Normals, "Normals", "Recompute normals, with hard edges where you want them."),
            ("Surface", Op.Tangents, "Tangents", "Recompute tangents for normal mapping."),
            ("UVs", Op.Unwrap, "Unwrap", "New UVs in a channel."),
            ("UVs", Op.Pack, "Pack", "Pack the existing UV islands into the unit square."),
            ("UVs", Op.LightmapUvs, "Lightmap UVs", "Non-overlapping UVs in channel 1, for meshes Unity's own generator fails on."),
            ("Voxel", Op.VoxelWrap, "Voxel Wrap", "A new closed surface around the mesh, from voxels."),
            ("Voxel", Op.Offset, "Offset", "Grow or shrink the surface, close gaps or remove thin parts."),
        };

        [SerializeField] Object _target, _tool;
        [SerializeField] bool _follow = true, _live, _wireframe = true, _checker, _showOriginal, _drawInScene = true;
        [SerializeField] Op _op = Op.Simplify;
        [SerializeField] int _uvChannel;
        [SerializeField] GeometryToolState _state;
        [SerializeReference] List<GeometryStep> _chain = new List<GeometryStep>();
        [SerializeField] List<string> _history = new List<string>();
        // Native meshes are adopted again after a script reload.
        [SerializeField] ulong _baseId, _resultId, _otherId;
        [SerializeField] int _baseUvs, _baseSubmeshes, _resultUvs, _resultSubmeshes, _otherUvs, _otherSubmeshes;

        AgesMesh _base, _result, _other, _toolMesh;
        GeometryRequest _request;
        GeometryOp _running;
        GeometryStep _pendingStep;
        string _pendingText;
        int _progressId = -1;
        bool _dirty;
        Matrix4x4 _toolPlacement;
        SerializedObject _serialized;

        Mesh _shown;
        Vector3[] _sceneLines;
        MeshPreviewView _preview;
        UvLayoutView _uvView;
        Label _uvText, _report, _info, _historyLabel, _help, _title;
        VisualElement _params;
        ProgressBar _progress;
        Button _run, _cancel, _keep, _discard, _replace, _save, _bake, _others;
        ObjectField _targetField;
        readonly Dictionary<Op, Button> _opButtons = new Dictionary<Op, Button>();

        protected override string SystemName => GeomSystem.Name;
        protected override string SystemPackage => GeomSystem.PackageName;
        protected override string DocsUrl => GeometryDocs.Url;
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/Geometry/Geometry Tools", priority = 3000)]
        [MenuItem("Tools/AGES/Geometry/Tools")]
        [AgesTool("com.twest.ages.geom", "Geometry Tools", Description = "Booleans, cuts, simplify, remesh, UVs and voxel tools")]
        public static GeometryToolsWindow Open()
        {
            var w = GetWindow<GeometryToolsWindow>("Geometry Tools");
            w.minSize = new Vector2(640, 420);
            return w;
        }

        [Shortcut("AGES/Geometry/Open Tools")]
        static void OpenShortcut() => Open();

        [MenuItem("CONTEXT/MeshFilter/AGES Geometry Tools")]
        static void FromContext(MenuCommand command) => Open().SetTarget(command.context);

        [MenuItem("Assets/AGES/Geometry/Open in Geometry Tools")]
        static void FromAsset() => Open().SetTarget(Selection.activeObject);

        [MenuItem("Assets/AGES/Geometry/Open in Geometry Tools", true)]
        static bool FromAssetValid() => MeshTarget.From(Selection.activeObject) != null;

        void OnEnable()
        {
            if (_state == null)
            {
                _state = CreateInstance<GeometryToolState>();
                _state.hideFlags = HideFlags.DontSave;
            }
            titleContent = new GUIContent("Geometry Tools");
            Selection.selectionChanged += OnSelection;
            SceneView.duringSceneGui += OnScene;
            Undo.undoRedoPerformed += OnUndo;
        }

        void OnDisable()
        {
            Selection.selectionChanged -= OnSelection;
            SceneView.duringSceneGui -= OnScene;
            Undo.undoRedoPerformed -= OnUndo;
            CancelAndWait();
            _preview?.Dispose();
            _preview = null;
            if (_shown != null) DestroyImmediate(_shown);
        }

        /// <summary>Closing the window frees its meshes (a script reload only disables it).</summary>
        void OnDestroy()
        {
            DisposeMeshes();
            if (_state != null) DestroyImmediate(_state);
        }

        protected override void BuildContent(VisualElement content)
        {
            var style = AgesStyles.LoadUss(GeomSystem.PackageName, "Editor/UI/Geometry.uss");
            if (style != null) content.styleSheets.Add(style);
            _preview?.Dispose();
            _opButtons.Clear();
            _serialized = new SerializedObject(_state);

            var follow = new ToolbarToggle { text = "Follow selection", value = _follow, tooltip = "Use the selected object as the target" };
            follow.RegisterValueChangedCallback(e =>
            {
                _follow = e.newValue;
                if (_follow) OnSelection();
            });
            Toolbar.Add(follow);

            var split = new TwoPaneSplitView(0, 210, TwoPaneSplitViewOrientation.Horizontal);
            split.viewDataKey = "ages-geom-tools-split";
            split.AddToClassList("ages-grow");
            content.Add(split);

            var side = new ScrollView(ScrollViewMode.Vertical);
            side.AddToClassList("ages-geom-side");
            split.Add(side);
            _targetField = new ObjectField { objectType = typeof(Object), tooltip = "A scene object with a mesh, or a mesh asset" };
            _targetField.SetValueWithoutNotify(_target);
            _targetField.RegisterValueChangedCallback(e => SetTarget(e.newValue));
            side.Add(new Label("Target"));
            side.Add(_targetField);
            _info = new Label();
            _info.AddToClassList("ages-muted");
            _info.style.whiteSpace = WhiteSpace.Normal;
            side.Add(_info);

            string group = null;
            foreach (var entry in Ops)
            {
                if (entry.group != group)
                {
                    group = entry.group;
                    var header = new Label(group);
                    header.AddToClassList("ages-geom-group");
                    side.Add(header);
                }
                Op op = entry.op;
                var button = new Button(() => Select(op)) { text = entry.label, tooltip = entry.help };
                button.AddToClassList("ages-geom-op");
                _opButtons[op] = button;
                side.Add(button);
            }

            var main = new ScrollView(ScrollViewMode.Vertical);
            main.AddToClassList("ages-geom-main");
            split.Add(main);

            var parameters = new AgesCard();
            _title = new Label();
            _title.AddToClassList("ages-card__title");
            parameters.Add(_title);
            _help = new Label();
            _help.AddToClassList("ages-muted");
            _help.style.whiteSpace = WhiteSpace.Normal;
            parameters.Add(_help);
            _params = new VisualElement();
            parameters.Add(_params);

            var run = new VisualElement();
            run.AddToClassList("ages-row");
            _run = new Button(() => Run()) { text = "Run", tooltip = "Run the operation and preview its result" };
            _run.AddToClassList("ages-primary");
            run.Add(_run);
            var live = new Toggle("Live preview") { value = _live, tooltip = "Run again whenever a setting or the tool object changes" };
            live.RegisterValueChangedCallback(e =>
            {
                _live = e.newValue;
                _dirty |= _live;
            });
            run.Add(live);
            _progress = new ProgressBar { lowValue = 0, highValue = 1 };
            _progress.AddToClassList("ages-geom-progress");
            run.Add(_progress);
            _cancel = new Button(() => _running?.Cancel()) { text = "Cancel" };
            run.Add(_cancel);
            parameters.Add(run);
            _report = new Label();
            _report.AddToClassList("ages-geom-report");
            parameters.Add(_report);
            main.Add(parameters);

            var view = new AgesCard();
            var toggles = new VisualElement();
            toggles.AddToClassList("ages-row");
            toggles.AddToClassList("ages-wrap");
            toggles.Add(Toggle("Wireframe", _wireframe, v => { _wireframe = v; _preview.Wireframe = v; }));
            toggles.Add(Toggle("UV checker", _checker, v => { _checker = v; _preview.Checker = v; }));
            toggles.Add(Toggle("Original", _showOriginal, v => { _showOriginal = v; ShowCurrent(); }));
            toggles.Add(Toggle("Draw in Scene", _drawInScene, v => { _drawInScene = v; SceneView.RepaintAll(); }));
            view.Add(toggles);
            _preview = new MeshPreviewView { Wireframe = _wireframe, Checker = _checker, UvChannel = _uvChannel };
            view.Add(_preview);
            var uvFold = new AgesSection("UV layout", "geom-uv", false);
            var channel = new SliderInt("Channel", 0, 7) { value = _uvChannel, showInputField = true };
            channel.RegisterValueChangedCallback(e =>
            {
                _uvChannel = e.newValue;
                _preview.UvChannel = e.newValue;
                _uvText.text = _uvView.Show(_shown, _uvChannel);
            });
            uvFold.Add(channel);
            _uvView = new UvLayoutView();
            uvFold.Add(_uvView);
            _uvText = new Label();
            _uvText.AddToClassList("ages-muted");
            uvFold.Add(_uvText);
            view.Add(uvFold);
            main.Add(view);

            var apply = new AgesCard("Result");
            _historyLabel = new Label();
            _historyLabel.AddToClassList("ages-geom-chain");
            apply.Add(_historyLabel);
            var chainRow = new VisualElement();
            chainRow.AddToClassList("ages-row");
            chainRow.AddToClassList("ages-wrap");
            _keep = new Button(Keep) { text = "Keep and Continue", tooltip = "Make this result the input of the next operation" };
            _discard = new Button(Discard) { text = "Discard" };
            chainRow.Add(_keep);
            chainRow.Add(_discard);
            chainRow.Add(new Button(() => SetTarget(_target)) { text = "Start Over", tooltip = "Import the target again" });
            apply.Add(chainRow);
            var applyRow = new VisualElement();
            applyRow.AddToClassList("ages-row");
            applyRow.AddToClassList("ages-wrap");
            _replace = new Button(() => Apply()) { text = "Apply to Target", tooltip = "Replace the target's mesh (Ctrl+Z undoes it)" };
            _replace.AddToClassList("ages-primary");
            _save = new Button(SaveAs) { text = "Save as Asset…" };
            _bake = new Button(BakeRecipeAs) { text = "Bake Recipe…", tooltip = "Save the kept operations as a GeometryRecipe" };
            _others = new Button(ApplyToOthers) { text = "Apply to Other Selected", tooltip = "Run the same operations on the other selected meshes" };
            applyRow.Add(_replace);
            applyRow.Add(_save);
            applyRow.Add(_bake);
            applyRow.Add(_others);
            apply.Add(applyRow);
            main.Add(apply);

            // Anything dropped on the window becomes the target.
            content.RegisterCallback<DragUpdatedEvent>(e =>
            {
                if (DragAndDrop.objectReferences.Length > 0 && MeshTarget.From(DragAndDrop.objectReferences[0]) != null)
                    DragAndDrop.visualMode = DragAndDropVisualMode.Link;
            });
            content.RegisterCallback<DragPerformEvent>(e =>
            {
                if (e.target is ObjectField || DragAndDrop.objectReferences.Length == 0) return;
                DragAndDrop.AcceptDrag();
                SetTarget(DragAndDrop.objectReferences[0]);
            });

            Adopt();
            Select(_op);
            if (_target == null && _follow) OnSelection();
            else ShowCurrent();
            UpdateButtons();
        }

        static Toggle Toggle(string label, bool value, Action<bool> changed)
        {
            var t = new Toggle { text = label, value = value };
            t.style.marginRight = 8;
            t.RegisterValueChangedCallback(e => changed(e.newValue));
            return t;
        }

        // ---- target ------------------------------------------------------------------

        void OnSelection()
        {
            if (!_follow || _preview == null || (_running != null && !_running.IsFinished)) return;
            // While there is an unapplied result, selecting something else does not throw it away.
            if (_result != null || _history.Count > 0) return;
            var picked = Selection.activeObject;
            if (picked != null && picked != _target && picked != _tool && MeshTarget.From(picked) != null) SetTarget(picked);
        }

        internal void SetTarget(Object target)
        {
            CancelAndWait();
            DisposeMeshes();
            _chain.Clear();
            _history.Clear();
            _target = target;
            _targetField?.SetValueWithoutNotify(target);
            var t = MeshTarget.From(target);
            if (t == null)
            {
                if (target != null) SetReport($"{target.name} has no mesh.", true);
                ShowCurrent();
                UpdateButtons();
                return;
            }
            try
            {
                _base = new AgesMesh(MeshOwner.Editor);
                var report = _base.SetMesh(t.Mesh);
                SetReport(report.Succeeded && report.Warnings == 0 && report.Note == null ? "" : report.ToString(), !report.Succeeded);
                if (t.Skinned != null) SetReport("Skinned mesh: results lose their skinning and can only be saved as new assets.", false);
                var info = _base.Info;
                _state.planePoint = _base.Bounds.center;
                _serialized?.Update();
                _info.text = $"{info.triangle_count:N0} triangles, {info.vertex_count:N0} vertices, {info.uv_layer_count} UV channel(s)" +
                             (info.boundary_edge_count > 0 ? $", {info.boundary_edge_count} open edges" : ", closed");
            }
            catch (Exception e)
            {
                SetReport(e.Message, true);
                _base?.Dispose();
                _base = null;
            }
            Store();
            ShowCurrent();
            UpdateButtons();
        }

        /// <summary>Re-wraps the native meshes after a script reload.</summary>
        void Adopt()
        {
            if (_base != null) return;
            _base = AgesMesh.Adopt(_baseId, _baseUvs, _baseSubmeshes);
            _result = AgesMesh.Adopt(_resultId, _resultUvs, _resultSubmeshes);
            _other = AgesMesh.Adopt(_otherId, _otherUvs, _otherSubmeshes);
        }

        void Store()
        {
            (_baseId, _baseUvs, _baseSubmeshes) = _base == null ? default : (_base.Id, _base.UvChannelMask, _base.SourceSubmeshCount);
            (_resultId, _resultUvs, _resultSubmeshes) =
                _result == null ? default : (_result.Id, _result.UvChannelMask, _result.SourceSubmeshCount);
            (_otherId, _otherUvs, _otherSubmeshes) =
                _other == null ? default : (_other.Id, _other.UvChannelMask, _other.SourceSubmeshCount);
        }

        void DisposeMeshes()
        {
            Adopt();
            _base?.Dispose();
            _result?.Dispose();
            _other?.Dispose();
            _toolMesh?.Dispose();
            _base = _result = _other = _toolMesh = null;
            Store();
        }

        // ---- parameters --------------------------------------------------------------

        internal void Select(Op op)
        {
            _op = op;
            foreach (var pair in _opButtons) pair.Value.EnableInClassList("ages-geom-op--on", pair.Key == op);
            var entry = Ops.First(o => o.op == op);
            _title.text = entry.label;
            _help.text = entry.help;
            _params.Unbind();
            _params.Clear();
            _serialized = new SerializedObject(_state);

            switch (op)
            {
                case Op.Boolean:
                    var tool = new ObjectField("Second mesh") { objectType = typeof(Object), tooltip = "Placed as it is in the scene" };
                    tool.SetValueWithoutNotify(_tool);
                    tool.RegisterValueChangedCallback(e =>
                    {
                        _tool = e.newValue;
                        _dirty |= _live;
                        UpdateButtons();
                    });
                    _params.Add(tool);
                    AddField("booleanKind", "Operation");
                    AddField("booleanSimplifyCut", "Simplify the cut");
                    break;
                case Op.PlaneCut:
                    AddField("planePoint", "Plane point");
                    AddField("planeNormal", "Plane normal");
                    AddField("cap", "Cap");
                    AddField("keepBothSides", "Keep both sides");
                    var row = new VisualElement();
                    row.AddToClassList("ages-row");
                    row.Add(new Button(() => SetPlane(_base?.Bounds.center ?? Vector3.zero, _state.planeNormal)) { text = "Center on Mesh" });
                    row.Add(new Button(() => SetPlane(_state.planePoint, -_state.planeNormal)) { text = "Flip Side" });
                    _params.Add(row);
                    break;
                case Op.SelfUnion: AddStep("selfUnion"); break;
                case Op.FillHoles: AddStep("fillHoles"); break;
                case Op.Weld: AddStep("weld"); break;
                case Op.Orient: AddStep("orient"); break;
                case Op.ConvexHull: AddStep("convexHull"); break;
                case Op.Simplify: AddStep("simplify"); break;
                case Op.Remesh: AddStep("remesh"); break;
                case Op.Normals: AddStep("normals"); break;
                case Op.Tangents: AddStep("tangents"); break;
                case Op.Unwrap: AddStep("unwrap"); break;
                case Op.Pack: AddStep("pack"); break;
                case Op.LightmapUvs: AddStep("lightmap"); break;
                case Op.VoxelWrap: AddStep("voxelWrap"); break;
                case Op.Offset: AddStep("offset"); break;
            }
            _params.TrackSerializedObjectValue(_serialized, _ =>
            {
                _dirty |= _live;
                SceneView.RepaintAll();
            });
            _dirty |= _live;
            SceneView.RepaintAll();
            UpdateButtons();
        }

        void SetPlane(Vector3 point, Vector3 normal)
        {
            AgesUndo.Record(_state, "Move Cut Plane");
            _state.planePoint = point;
            _state.planeNormal = normal;
            _serialized.Update();
            _dirty |= _live;
            SceneView.RepaintAll();
        }

        void AddField(string path, string label)
        {
            var field = new PropertyField(_serialized.FindProperty(path), label);
            field.Bind(_serialized);
            _params.Add(field);
        }

        void AddStep(string path)
        {
            var step = _serialized.FindProperty(path);
            var end = step.GetEndProperty();
            var it = step.Copy();
            bool enter = true;
            while (it.NextVisible(enter) && !SerializedProperty.EqualContents(it, end))
            {
                enter = false;
                if (it.name == nameof(GeometryStep.disabled)) continue;
                var field = new PropertyField(it.Copy());
                field.Bind(_serialized);
                _params.Add(field);
            }
        }

        GeometryStep StepFor(Op op)
        {
            switch (op)
            {
                case Op.SelfUnion: return _state.selfUnion;
                case Op.FillHoles: return _state.fillHoles;
                case Op.Weld: return _state.weld;
                case Op.Orient: return _state.orient;
                case Op.ConvexHull: return _state.convexHull;
                case Op.Simplify: return _state.simplify;
                case Op.Remesh: return _state.remesh;
                case Op.Normals: return _state.normals;
                case Op.Tangents: return _state.tangents;
                case Op.Unwrap: return _state.unwrap;
                case Op.Pack: return _state.pack;
                case Op.LightmapUvs: return _state.lightmap;
                case Op.VoxelWrap: return _state.voxelWrap;
                case Op.Offset: return _state.offset;
                default: return null;
            }
        }

        static GeometryStep CopyStep(GeometryStep s) =>
            s == null ? null : (GeometryStep)JsonUtility.FromJson(JsonUtility.ToJson(s), s.GetType());

        // ---- running -----------------------------------------------------------------

        /// <summary>
        /// Runs the selected operation on a copy of the current mesh: as a job, or on this
        /// thread when `wait` is set.
        /// </summary>
        internal bool Run(bool wait = false)
        {
            if (_base == null)
            {
                SetReport("Pick a target mesh first.", true);
                return false;
            }
            if (_running != null && !_running.IsFinished) return false;
            _dirty = false;
            try
            {
                DiscardResult();
                _result = _base.Clone(MeshOwner.Editor);
                _request = Build(_result, out _pendingStep, out _pendingText);
                if (_request == null)
                {
                    DiscardResult();
                    return false;
                }
                if (wait)
                {
                    Finished(_request.Execute());
                    return true;
                }
                _running = _request.Run();
                _running.Completed += OnCompleted;
                _progressId = Progress.Start("AGES Geometry: " + _request.Name);
                var op = _running;
                Progress.RegisterCancelCallback(_progressId, () =>
                {
                    op.Cancel();
                    return true;
                });
                SetReport("Working…", false);
            }
            catch (Exception e)
            {
                SetReport(e.Message, true);
                CleanRequest();
                DiscardResult();
                return false;
            }
            Store();
            UpdateButtons();
            return true;
        }

        GeometryRequest Build(AgesMesh mesh, out GeometryStep step, out string text)
        {
            step = null;
            text = Ops.First(o => o.op == _op).label;
            if (_op == Op.Boolean)
            {
                var tool = MeshTarget.From(_tool);
                if (tool == null)
                {
                    SetReport("Pick the second mesh.", true);
                    return null;
                }
                var target = MeshTarget.From(_target);
                _toolMesh?.Dispose();
                _toolMesh = new AgesMesh(MeshOwner.Editor);
                _toolMesh.SetMesh(tool.Mesh).ThrowIfFailed();
                _toolPlacement = target.LocalToWorld.inverse * tool.LocalToWorld;
                var options = GeometryDefaults.Boolean(_state.booleanKind);
                if (_state.booleanSimplifyCut) options.flags |= AgesGeomH.AGES_GEOM_BOOL_SIMPLIFY_NEW_EDGES;
                text = $"Boolean {ObjectNames.NicifyVariableName(_state.booleanKind.ToString()).ToLower()} with {tool.Name}";
                return AgesGeometry.Boolean(mesh, _toolMesh, mesh, options, null, _toolPlacement);
            }
            if (_op == Op.PlaneCut)
            {
                if (_state.planeNormal.sqrMagnitude < 1e-12f)
                {
                    SetReport("The plane normal is zero.", true);
                    return null;
                }
                if (_state.keepBothSides) _other = new AgesMesh(MeshOwner.Editor);
                var plane = new Plane(_state.planeNormal.normalized, _state.planePoint);
                return AgesGeometry.PlaneCut(mesh, plane, _other, GeometryDefaults.PlaneCut(_state.cap));
            }
            var source = StepFor(_op);
            step = CopyStep(source);
            source.Prepare(mesh);
            return source.Create(mesh);
        }

        void OnCompleted(GeometryOp op)
        {
            if (_progressId >= 0)
            {
                Progress.Finish(_progressId, op.Report.Succeeded ? Progress.Status.Succeeded
                    : op.Report.Cancelled ? Progress.Status.Canceled : Progress.Status.Failed);
                _progressId = -1;
            }
            _running = null;
            Finished(op.Report);
        }

        void Finished(GeometryReport report)
        {
            CleanRequest();
            _toolMesh?.Dispose();
            _toolMesh = null;
            if (!report.Succeeded)
            {
                DiscardResult();
                SetReport(report.ToString(), !report.Cancelled);
            }
            else
            {
                string extra = "";
                if (_result != null)
                {
                    var info = _result.Info;
                    extra = $"  {info.triangle_count:N0} triangles, {info.vertex_count:N0} vertices.";
                }
                SetReport(report + "." + extra, false);
            }
            Store();
            ShowCurrent();
            UpdateButtons();
        }

        void CleanRequest()
        {
            _request?.Dispose();
            _request = null;
        }

        void CancelAndWait()
        {
            if (_running == null || _running.IsFinished) return;
            _running.Cancel();
            _running.Complete(); // raises OnCompleted
        }

        void DiscardResult()
        {
            _result?.Dispose();
            _other?.Dispose();
            _result = _other = null;
            Store();
        }

        void Discard()
        {
            CancelAndWait();
            DiscardResult();
            SetReport("", false);
            ShowCurrent();
            UpdateButtons();
        }

        internal void Keep()
        {
            if (_result == null) return;
            _base.Dispose();
            _base = _result;
            _result = null;
            _chain.Add(_pendingStep);
            _history.Add(_pendingText);
            Store();
            ShowCurrent();
            UpdateButtons();
        }

        AgesMesh Current => _result ?? _base;

        void ShowCurrent()
        {
            if (_preview == null) return;
            if (_shown == null) _shown = new Mesh { hideFlags = HideFlags.HideAndDontSave };
            _shown.Clear();
            var mesh = _showOriginal ? MeshTarget.From(_target)?.Mesh : null;
            if (mesh == null && Current != null) Current.ToMesh(_shown);
            var shown = mesh != null ? mesh : _shown;
            _preview.Show(shown);
            _uvText.text = _uvView.Show(shown, _uvChannel);
            _sceneLines = null;
            SceneView.RepaintAll();
            _historyLabel.text = _history.Count == 0
                ? (_result != null ? "One result, not yet kept." : "No operations kept yet.")
                : "Kept: " + string.Join(" → ", _history) + (_result != null ? $"  (+ {_pendingText}, not yet kept)" : "");
        }

        void UpdateButtons()
        {
            if (_run == null) return;
            bool running = _running != null && !_running.IsFinished;
            bool hasResult = !running && _result != null;
            bool changed = hasResult || _history.Count > 0;
            _run.SetEnabled(!running && _base != null && (_op != Op.Boolean || _tool != null));
            _cancel.style.display = running ? DisplayStyle.Flex : DisplayStyle.None;
            _progress.style.display = running ? DisplayStyle.Flex : DisplayStyle.None;
            _keep.SetEnabled(hasResult);
            _discard.SetEnabled(hasResult);
            _replace.SetEnabled(!running && changed);
            _save.SetEnabled(!running && Current != null);
            _bake.SetEnabled(!running && (_chain.Any(s => s != null) || (_result != null && _pendingStep != null)));
            _others.SetEnabled(!running && Selection.objects.Length > 1 && (_chain.Any(s => s != null) || _pendingStep != null));
        }

        void SetReport(string text, bool failed)
        {
            if (_report == null) return;
            _report.text = text;
            _report.EnableInClassList("ages-geom-report--failed", failed);
            _report.style.display = string.IsNullOrEmpty(text) ? DisplayStyle.None : DisplayStyle.Flex;
        }

        protected override void OnRefresh()
        {
            if (_run == null) return;
            if (_running != null && !_running.IsFinished)
            {
                float p = _running.Progress;
                _progress.value = p;
                _progress.title = $"{_running.Name} {p:P0}";
                if (_progressId >= 0) Progress.Report(_progressId, p);
            }
            if (_live && _op == Op.Boolean && _tool != null)
            {
                var tool = MeshTarget.From(_tool);
                var target = MeshTarget.From(_target);
                if (tool != null && target != null && target.LocalToWorld.inverse * tool.LocalToWorld != _toolPlacement) _dirty = true;
            }
            if (_live && _dirty && _base != null)
            {
                // Settings changed while running: cancel, then run with the new ones.
                if (_running != null && !_running.IsFinished) _running.Cancel();
                else Run();
            }
            UpdateButtons();
        }

        // ---- applying ----------------------------------------------------------------

        /// <summary>Writes the current mesh over the target, undoably.</summary>
        internal bool Apply()
        {
            var target = MeshTarget.From(_target);
            if (target == null || Current == null) return false;
            var mesh = new Mesh { name = target.Mesh.name };
            Current.ToMesh(mesh);
            using (AgesUndo.Group("Apply Geometry"))
            {
                if (!target.Replace(mesh, "Apply Geometry", out string problem))
                {
                    DestroyImmediate(mesh);
                    SetReport(problem, true);
                    return false;
                }
                if (_other != null && _result != null && target.InScene) CreateOtherHalf(target);
            }
            ShowNotification(new GUIContent("Applied to " + target.Name));
            SetTarget(_target);
            return true;
        }

        void CreateOtherHalf(MeshTarget target)
        {
            var mesh = new Mesh { name = target.Mesh.name + " (other side)" };
            _other.ToMesh(mesh);
            var go = new GameObject(target.Name + " (other side)", typeof(MeshFilter), typeof(MeshRenderer));
            go.transform.SetParent(target.GameObject.transform.parent, false);
            go.transform.localPosition = target.GameObject.transform.localPosition;
            go.transform.localRotation = target.GameObject.transform.localRotation;
            go.transform.localScale = target.GameObject.transform.localScale;
            go.GetComponent<MeshFilter>().sharedMesh = mesh;
            var materials = target.Materials;
            if (materials != null) go.GetComponent<MeshRenderer>().sharedMaterials = materials;
            Undo.RegisterCreatedObjectUndo(mesh, "Apply Geometry");
            Undo.RegisterCreatedObjectUndo(go, "Apply Geometry");
        }

        void SaveAs()
        {
            var target = MeshTarget.From(_target);
            if (target == null) return;
            string path = EditorUtility.SaveFilePanelInProject("Save mesh", MeshTarget.Safe(target.Name), "asset", "");
            if (!string.IsNullOrEmpty(path)) SaveTo(path);
        }

        internal Mesh SaveTo(string path)
        {
            if (Current == null) return null;
            var mesh = new Mesh();
            Current.ToMesh(mesh);
            mesh = MeshTarget.SaveAsset(mesh, path);
            AssetDatabase.SaveAssets();
            if (_other != null && _result != null)
            {
                var other = new Mesh();
                _other.ToMesh(other);
                MeshTarget.SaveAsset(other, path.Replace(".asset", " other side.asset"));
            }
            EditorGUIUtility.PingObject(mesh);
            ShowNotification(new GUIContent("Saved " + mesh.name));
            return mesh;
        }

        void BakeRecipeAs()
        {
            string path = EditorUtility.SaveFilePanelInProject("Save recipe", "GeometryRecipe", "asset", "");
            if (!string.IsNullOrEmpty(path)) BakeRecipe(path);
        }

        List<GeometryStep> Steps()
        {
            var steps = _chain.Where(s => s != null).Select(CopyStep).ToList();
            if (_result != null && _pendingStep != null) steps.Add(CopyStep(_pendingStep));
            return steps;
        }

        internal GeometryRecipe BakeRecipe(string path)
        {
            var recipe = CreateInstance<GeometryRecipe>();
            recipe.steps = Steps();
            AssetDatabase.CreateAsset(recipe, AssetDatabase.GenerateUniqueAssetPath(path));
            AssetDatabase.SaveAssets();
            int skipped = _chain.Count(s => s == null);
            ShowNotification(new GUIContent(skipped == 0 ? "Recipe saved"
                : $"Recipe saved ({skipped} boolean or cut step(s) cannot be part of a recipe)"));
            EditorGUIUtility.PingObject(recipe);
            return recipe;
        }

        void ApplyToOthers()
        {
            var main = MeshTarget.From(_target);
            var steps = Steps();
            var others = MeshTarget.Selected().Where(t => main == null || t.Mesh != main.Mesh || t.GameObject != main.GameObject).ToList();
            int done = 0, failed = 0;
            using (AgesUndo.Group("Apply Geometry to Selection"))
            {
                foreach (var target in others)
                {
                    using (var mesh = new AgesMesh())
                    {
                        bool ok = mesh.SetMesh(target.Mesh).Succeeded;
                        foreach (var step in steps)
                            ok = ok && step.Apply(mesh).Log(target.GameObject).Succeeded;
                        var result = new Mesh { name = target.Mesh.name };
                        if (ok) mesh.ToMesh(result);
                        if (ok && target.Replace(result, "Apply Geometry to Selection", out _)) done++;
                        else
                        {
                            DestroyImmediate(result);
                            failed++;
                        }
                    }
                }
            }
            SetReport($"Applied to {done} mesh(es)" + (failed > 0 ? $", {failed} failed (see the Console)." : "."), failed > 0);
        }

        void OnUndo()
        {
            _serialized?.Update();
            _dirty |= _live;
            // The target's mesh may have changed back: import it again if nothing is pending.
            if (_result == null && _history.Count == 0 && _target != null && (_running == null || _running.IsFinished)) SetTarget(_target);
        }

        // ---- scene view --------------------------------------------------------------

        void OnScene(SceneView view)
        {
            var target = MeshTarget.From(_target);
            if (target == null || !target.InScene || _base == null) return;
            Matrix4x4 m = target.LocalToWorld;

            if (_drawInScene && _result != null && _shown != null && _shown.vertexCount > 0 && Event.current.type == EventType.Repaint)
            {
                if (_sceneLines == null) _sceneLines = Lines(_shown);
                using (new Handles.DrawingScope(new Color(0.25f, 0.8f, 1f, 0.8f), m))
                    Handles.DrawLines(_sceneLines);
            }

            if (_op != Op.PlaneCut || _state.planeNormal.sqrMagnitude < 1e-12f) return;
            Vector3 point = m.MultiplyPoint3x4(_state.planePoint);
            Vector3 normal = m.inverse.transpose.MultiplyVector(_state.planeNormal).normalized;
            var rotation = Quaternion.FromToRotation(Vector3.up, normal);
            float size = Mathf.Max(0.05f, m.MultiplyVector(_base.Bounds.extents).magnitude * 1.2f);
            var corners = new[]
            {
                point + rotation * new Vector3(-size, 0, -size), point + rotation * new Vector3(-size, 0, size),
                point + rotation * new Vector3(size, 0, size), point + rotation * new Vector3(size, 0, -size),
            };
            Handles.DrawSolidRectangleWithOutline(corners, new Color(0.3f, 0.6f, 1f, 0.08f), new Color(0.3f, 0.7f, 1f, 0.9f));
            Handles.ArrowHandleCap(0, point, Quaternion.LookRotation(normal), size * 0.6f, EventType.Repaint);

            EditorGUI.BeginChangeCheck();
            Vector3 moved = Handles.PositionHandle(point, Tools.pivotRotation == PivotRotation.Local ? rotation : Quaternion.identity);
            Quaternion turned = Handles.RotationHandle(rotation, point);
            if (!EditorGUI.EndChangeCheck()) return;
            SetPlane(m.inverse.MultiplyPoint3x4(moved), m.transpose.MultiplyVector(turned * Vector3.up).normalized);
        }

        static Vector3[] Lines(Mesh mesh)
        {
            const int Max = 30000;
            var v = mesh.vertices;
            var t = mesh.triangles;
            int triangles = Mathf.Min(t.Length / 3, Max);
            var lines = new Vector3[triangles * 6];
            for (int i = 0; i < triangles; i++)
                for (int e = 0; e < 3; e++)
                {
                    lines[i * 6 + e * 2] = v[t[i * 3 + e]];
                    lines[i * 6 + e * 2 + 1] = v[t[i * 3 + (e + 1) % 3]];
                }
            return lines;
        }
    }
}
