// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Geometry.EditorTools
{
    /// <summary>
    /// Builds an LODGroup on each selected object from simplified copies of its mesh,
    /// saved as mesh assets. Runs in the background with progress and cancel.
    /// </summary>
    [AgesCapture(480, 560, Name = "geom-lod-generator")]
    public sealed class LodGeneratorWindow : AgesWindow
    {
        const string Suffix = "_LOD";

        [SerializeField] List<LodLevel> _levels = GeometryLods.DefaultLevels();
        [SerializeField] bool _remeshFirst;
        [SerializeField, Min(0)] float _edgeLength;
        [SerializeField] string _folder = "Assets/AgesGeometry/LODs";

        sealed class Job
        {
            public MeshTarget Target;
            public AgesMesh Source, Work;
            public readonly List<Mesh> Meshes = new List<Mesh>();
            public readonly List<float> Heights = new List<float>();
        }

        readonly Queue<MeshTarget> _queue = new Queue<MeshTarget>();
        Job _job;
        GeometryRequest _request;
        GeometryOp _op;
        int _level, _done, _total, _progressId = -1;
        bool _cancelled;
        Button _generate, _cancel;
        ProgressBar _progress;
        Label _targets, _result;

        protected override string SystemName => GeomSystem.Name;
        protected override string SystemPackage => GeomSystem.PackageName;
        protected override string DocsUrl => GeometryDocs.Url;
        protected override int RefreshMs => 100;

        public bool Busy => _job != null || _queue.Count > 0;

        [MenuItem("Window/AGES/Geometry/LOD Generator", priority = 3002)]
        [MenuItem("Tools/AGES/Geometry/Generate LODs")]
        [AgesTool("com.twest.ages.geom", "LOD Generator", Description = "LODGroups from simplified copies of the selected meshes")]
        public static LodGeneratorWindow Open()
        {
            var w = GetWindow<LodGeneratorWindow>("LOD Generator");
            w.minSize = new Vector2(360, 360);
            return w;
        }

        void OnEnable()
        {
            titleContent = new GUIContent("LOD Generator");
            Selection.selectionChanged += ShowTargets;
        }

        void OnDisable()
        {
            Selection.selectionChanged -= ShowTargets;
            Cancel();
            if (_op != null && !_op.IsFinished) _op.Complete();
            Stop();
        }

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);
            var serialized = new SerializedObject(this);

            _targets = new Label();
            _targets.style.whiteSpace = WhiteSpace.Normal;
            scroll.Add(_targets);

            var levels = new PropertyField(serialized.FindProperty(nameof(_levels)), "Levels");
            levels.Bind(serialized);
            scroll.Add(levels);
            var remesh = new PropertyField(serialized.FindProperty(nameof(_remeshFirst)), "Remesh first");
            remesh.tooltip = "Even out triangle sizes before simplifying (loses some detail)";
            remesh.Bind(serialized);
            scroll.Add(remesh);
            var edge = new PropertyField(serialized.FindProperty(nameof(_edgeLength)), "Remesh edge length (m)");
            edge.tooltip = "0 = the mesh's average";
            edge.Bind(serialized);
            scroll.Add(edge);
            var folder = new PropertyField(serialized.FindProperty(nameof(_folder)), "Save meshes in");
            folder.Bind(serialized);
            scroll.Add(folder);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            _generate = new Button(Generate) { text = "Generate LODs" };
            _generate.AddToClassList("ages-primary");
            row.Add(_generate);
            _progress = new ProgressBar { lowValue = 0, highValue = 1 };
            _progress.style.flexGrow = 1;
            row.Add(_progress);
            _cancel = new Button(Cancel) { text = "Cancel" };
            row.Add(_cancel);
            scroll.Add(row);
            _result = new Label();
            _result.style.whiteSpace = WhiteSpace.Normal;
            scroll.Add(_result);
            ShowTargets();
        }

        static List<MeshTarget> Targets() => MeshTarget.Selected().Where(t => t.InScene && t.Filter != null).ToList();

        void ShowTargets()
        {
            if (_targets == null) return;
            var targets = Targets();
            _targets.text = targets.Count == 0
                ? "Select one or more scene objects with a MeshFilter."
                : string.Join("\n", targets.Take(10).Select(t => $"{t.Name}: {t.Mesh.name}")) +
                  (targets.Count > 10 ? $"\n… and {targets.Count - 10} more" : "");
            _generate?.SetEnabled(targets.Count > 0 && !Busy);
        }

        /// <summary>Queues the selected objects and starts.</summary>
        internal void Generate()
        {
            if (Busy) return;
            foreach (var t in Targets()) _queue.Enqueue(t);
            if (_queue.Count == 0 || _levels.Count == 0) return;
            _cancelled = false;
            _done = 0;
            _total = _queue.Count * _levels.Count;
            _progressId = Progress.Start("AGES Geometry: LODs");
            Progress.RegisterCancelCallback(_progressId, () =>
            {
                Cancel();
                return true;
            });
            EditorApplication.update += Step;
            Step();
        }

        /// <summary>Runs the whole queue on this thread (batch mode).</summary>
        internal void GenerateNow()
        {
            Generate();
            while (Busy)
            {
                _op?.Complete();
                Step();
            }
        }

        void Cancel()
        {
            if (!Busy) return;
            _cancelled = true;
            _op?.Cancel();
        }

        void Stop()
        {
            EditorApplication.update -= Step;
            _queue.Clear();
            _request?.Dispose();
            _request = null;
            _op = null;
            _job?.Source?.Dispose();
            _job?.Work?.Dispose();
            _job = null;
            if (_progressId >= 0) Progress.Finish(_progressId, _cancelled ? Progress.Status.Canceled : Progress.Status.Succeeded);
            _progressId = -1;
        }

        /// <summary>One simplification at a time, advanced on editor updates.</summary>
        void Step()
        {
            if (_op != null && !_op.IsDone) return;
            if (_op != null)
            {
                var report = _op.Complete();
                _op = null;
                _request.Dispose();
                _request = null;
                if (report.Succeeded)
                {
                    var mesh = new Mesh { name = MeshTarget.Safe(_job.Target.Name) + Suffix + (_level + 1) };
                    _job.Work.ToMesh(mesh);
                    _job.Meshes.Add(MeshTarget.SaveAsset(mesh, $"{_folder.TrimEnd('/')}/{mesh.name}.asset"));
                    _job.Heights.Add(_levels[_level].screenHeight);
                }
                else if (!report.Cancelled) report.Log(_job.Target.GameObject);
                _level++;
                _done++;
            }
            if (_cancelled)
            {
                Finish($"Cancelled after {_done} of {_total} levels.");
                return;
            }
            if (_job != null && _level >= _levels.Count)
            {
                Build(_job);
                _job.Source.Dispose();
                _job.Work.Dispose();
                _job = null;
            }
            if (_job == null)
            {
                if (_queue.Count == 0)
                {
                    AssetDatabase.SaveAssets();
                    Finish($"Made {_done} levels.");
                    return;
                }
                var target = _queue.Dequeue();
                _job = new Job { Target = target, Source = new AgesMesh(MeshOwner.Editor), Work = new AgesMesh(MeshOwner.Editor) };
                _level = 0;
                var import = _job.Source.SetMesh(target.Mesh).Log(target.GameObject);
                if (!import.Succeeded)
                {
                    _level = _levels.Count;
                    _done += _levels.Count;
                    return;
                }
                if (_remeshFirst) new RemeshStep { edgeLength = _edgeLength }.Apply(_job.Source).Log(target.GameObject);
            }
            _job.Work.CopyFrom(_job.Source);
            int triangles = Mathf.Max(4, Mathf.RoundToInt(_job.Source.TriangleCount * _levels[_level].trianglePercent / 100f));
            _request = AgesGeometry.Simplify(_job.Work, GeometryDefaults.Simplify(triangles));
            _op = _request.Run();
        }

        void Finish(string message)
        {
            Stop();
            if (_result != null) _result.text = message;
            ShowTargets();
        }

        /// <summary>LOD0 is the object's own renderer; each further level is a child.</summary>
        static void Build(Job job)
        {
            var go = job.Target.GameObject;
            if (go == null || job.Meshes.Count == 0 || !go.TryGetComponent<MeshRenderer>(out var renderer)) return;
            using (AgesUndo.Group("Generate LODs"))
            {
                for (int i = go.transform.childCount - 1; i >= 0; i--)
                {
                    var child = go.transform.GetChild(i);
                    if (child.name.StartsWith(go.name + Suffix, StringComparison.Ordinal)) Undo.DestroyObjectImmediate(child.gameObject);
                }
                var lods = LodAssembly.Make(go, renderer, job.Meshes, job.Heights,
                                            child => Undo.RegisterCreatedObjectUndo(child, "Generate LODs"));
                var group = go.TryGetComponent<LODGroup>(out var existing) ? existing : Undo.AddComponent<LODGroup>(go);
                AgesUndo.Record(group, "Generate LODs");
                group.SetLODs(lods);
                group.RecalculateBounds();
                AgesUndo.Changed(group);
            }
        }

        protected override void OnRefresh()
        {
            if (_progress == null) return;
            bool busy = Busy;
            _generate.SetEnabled(!busy && Targets().Count > 0);
            _cancel.style.display = busy ? DisplayStyle.Flex : DisplayStyle.None;
            _progress.style.display = busy ? DisplayStyle.Flex : DisplayStyle.None;
            if (!busy) return;
            float p = (_done + (_op?.Progress ?? 0)) / Mathf.Max(1, _total);
            _progress.value = p;
            _progress.title = $"{_done}/{_total} levels";
            if (_progressId >= 0) Progress.Report(_progressId, p);
        }
    }
}
