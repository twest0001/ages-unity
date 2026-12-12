// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Geometry.EditorTools
{
    /// <summary>What is wrong with a mesh, drawn in the Scene view, with one-click fixes.</summary>
    [AgesCapture(480, 640, Name = "geom-mesh-report")]
    public sealed class MeshReportWindow : AgesWindow
    {
        const int MaxDrawn = 20000;

        [SerializeField] Object _target;
        [SerializeField] bool _follow = true, _highlight = true;

        Mesh _analysed;
        int _analysedStamp;
        Vector3[] _openEdges = Array.Empty<Vector3>();
        Vector3[] _degenerate = Array.Empty<Vector3>();
        ObjectField _field;
        StatsPanel _stats;
        Label _highlightText;

        protected override string SystemName => GeomSystem.Name;
        protected override string SystemPackage => GeomSystem.PackageName;
        protected override string DocsUrl => GeometryDocs.Url;
        protected override int RefreshMs => 300;

        [MenuItem("Window/AGES/Geometry Processing/Mesh Report", priority = 3001)]
        [AgesTool("com.twest.ages.geom", "Mesh Report", Description = "Open edges, bad triangles, volume; highlights and fixes")]
        public static MeshReportWindow Open()
        {
            var w = GetWindow<MeshReportWindow>("Mesh Report");
            w.minSize = new Vector2(320, 320);
            return w;
        }

        [MenuItem("Assets/AGES/Geometry Processing/Mesh Report")]
        static void FromAsset() => Open().SetTarget(Selection.activeObject);

        [MenuItem("Assets/AGES/Geometry Processing/Mesh Report", true)]
        static bool FromAssetValid() => MeshTarget.From(Selection.activeObject) != null;

        void OnEnable()
        {
            titleContent = new GUIContent("Mesh Report");
            Selection.selectionChanged += OnSelection;
            SceneView.duringSceneGui += OnScene;
            Undo.undoRedoPerformed += Reanalyse;
        }

        void OnDisable()
        {
            Selection.selectionChanged -= OnSelection;
            SceneView.duringSceneGui -= OnScene;
            Undo.undoRedoPerformed -= Reanalyse;
        }

        protected override void BuildContent(VisualElement content)
        {
            var intersections = new ToolbarButton(() => Analyse(true))
            {
                text = "Find Self-Intersections",
                tooltip = "Tests triangle pairs; slow on large meshes",
            };
            Toolbar.Add(intersections);

            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);
            var follow = new Toggle("Follow selection") { value = _follow };
            follow.RegisterValueChangedCallback(e =>
            {
                _follow = e.newValue;
                OnSelection();
            });
            _field = new ObjectField("Mesh") { objectType = typeof(Object) };
            _field.SetValueWithoutNotify(_target);
            _field.RegisterValueChangedCallback(e => SetTarget(e.newValue));
            scroll.Add(_field);
            scroll.Add(follow);
            var highlight = new Toggle("Highlight in Scene view") { value = _highlight };
            highlight.RegisterValueChangedCallback(e =>
            {
                _highlight = e.newValue;
                SceneView.RepaintAll();
            });
            scroll.Add(highlight);
            _highlightText = new Label();
            _highlightText.AddToClassList("ages-muted");
            _highlightText.style.whiteSpace = WhiteSpace.Normal;
            scroll.Add(_highlightText);
            _stats = new StatsPanel();
            scroll.Add(_stats);

            if (_target == null && _follow) OnSelection();
            else Analyse(false);
        }

        void OnSelection()
        {
            if (!_follow || _field == null) return;
            var picked = Selection.activeObject;
            if (picked != null && MeshTarget.From(picked) != null) SetTarget(picked);
        }

        internal void SetTarget(Object target)
        {
            _target = target;
            _field?.SetValueWithoutNotify(target);
            Analyse(false);
        }

        void Reanalyse() => Analyse(false);

        protected override void OnRefresh()
        {
            // The mesh changed under us (a tool applied, an import finished).
            var t = MeshTarget.From(_target);
            if (t != null && (t.Mesh != _analysed || EditorUtility.GetDirtyCount(t.Mesh) != _analysedStamp)) Analyse(false);
        }

        internal AgesGeomMeshCheck Analyse(bool selfIntersections)
        {
            var result = default(AgesGeomMeshCheck);
            if (_stats == null) return result;
            _openEdges = Array.Empty<Vector3>();
            _degenerate = Array.Empty<Vector3>();
            _highlightText.text = "";
            _stats.ClearRows();
            var target = MeshTarget.From(_target);
            _analysed = target?.Mesh;
            if (target == null)
            {
                _highlightText.text = "Pick a mesh, or select an object that has one.";
                Issues.Set(Array.Empty<AgesIssue>());
                return result;
            }
            _analysedStamp = EditorUtility.GetDirtyCount(target.Mesh);
            try
            {
                using (var mesh = new AgesMesh())
                {
                    var import = mesh.SetMesh(target.Mesh);
                    import.ThrowIfFailed();
                    var info = mesh.Info;
                    result = mesh.CheckMesh(selfIntersections);

                    _stats.Set("Triangles", info.triangle_count.ToString("N0"));
                    _stats.Set("Vertices (welded)", info.vertex_count.ToString("N0"));
                    _stats.Set("Vertices (in the Mesh)", target.Mesh.vertexCount.ToString("N0"));
                    _stats.Set("UV channels", info.uv_layer_count.ToString());
                    _stats.Set("Open edges", info.boundary_edge_count.ToString("N0"), Level(info.boundary_edge_count));
                    _stats.Set("Boundary loops", result.boundary_loops.ToString("N0"));
                    _stats.Set("Connected parts", result.components.ToString("N0"));
                    _stats.Set("Bowtie vertices", result.bowtie_vertices.ToString("N0"), Level(result.bowtie_vertices));
                    _stats.Set("Degenerate triangles", result.degenerate_triangles.ToString("N0"), Level(result.degenerate_triangles));
                    _stats.Set("Area", result.area.ToString("0.#####") + " m²");
                    _stats.Set("Volume", info.boundary_edge_count == 0 ? result.volume.ToString("0.#####") + " m³" : "(not closed)");
                    var size = mesh.Bounds.size;
                    _stats.Set("Size", $"{size.x:0.###} × {size.y:0.###} × {size.z:0.###} m");
                    if (selfIntersections)
                        _stats.Set("Self-intersects",
                                   (result.problems & AgesGeomH.AGES_GEOM_PROBLEM_SELF_INTERSECTING) != 0 ? "yes" : "no");
                    Highlights(mesh);
                    Issues.Set(Problems(target, info, result, import, selfIntersections));
                }
            }
            catch (Exception e)
            {
                Issues.Set(new[] { AgesIssue.Error(e.Message, target.Mesh) });
            }
            SceneView.RepaintAll();
            return result;
        }

        static AgesStatus Level(int count) => count == 0 ? AgesStatus.Ok : AgesStatus.Warn;

        IEnumerable<AgesIssue> Problems(MeshTarget target, AgesGeomMeshInfo info, AgesGeomMeshCheck check, GeometryReport import,
                                        bool selfIntersections)
        {
            if ((import.Warnings & GeometryWarnings.NonManifoldSplit) != 0)
                yield return AgesIssue.Warning("Some edges are shared by more than two triangles (non-manifold): edit the mesh so each edge joins two triangles, or avoid boolean and volume operations on it.", target.Mesh);
            if (info.boundary_edge_count > 0)
                yield return AgesIssue.Warning($"{check.boundary_loops} open boundary loop(s): booleans and volumes need a closed mesh.",
                                               target.Mesh).WithFix("Fill holes", () => Fix(new FillHolesStep()));
            if ((import.Warnings & GeometryWarnings.DegenerateSkipped) != 0)
                yield return AgesIssue.Warning("Some triangles use the same vertex twice.", target.Mesh)
                    .WithFix("Remove them", () => Fix(null));
            if (check.degenerate_triangles > 0)
                yield return AgesIssue.Warning($"{check.degenerate_triangles} triangle(s) have no area.", target.Mesh)
                    .WithFix("Weld", () => Fix(new WeldStep()));
            if (info.boundary_edge_count == 0 && info.triangle_count > 0 && check.volume < 0)
                yield return AgesIssue.Error("The mesh is inside out.", target.Mesh).WithFix("Flip it outward", () => Fix(new OrientStep()));
            if (selfIntersections && (check.problems & AgesGeomH.AGES_GEOM_PROBLEM_SELF_INTERSECTING) != 0)
                yield return AgesIssue.Warning("Triangles pass through each other.", target.Mesh)
                    .WithFix("Self union", () => Fix(new SelfUnionStep()));
            if ((check.problems & AgesGeomH.AGES_GEOM_PROBLEM_INVALID) != 0)
                yield return AgesIssue.Error("The mesh failed an internal consistency check: read the Console message, then re-export the mesh from its source application.", target.Mesh);
        }

        /// <summary>Runs one step (or just the import's cleanup) and puts the result back, with Undo.</summary>
        void Fix(GeometryStep step)
        {
            var target = MeshTarget.From(_target);
            if (target == null) return;
            using (var mesh = new AgesMesh())
            {
                if (!mesh.SetMesh(target.Mesh).Log(target.Mesh).Succeeded) return;
                if (step != null && !step.Apply(mesh).Log(target.Mesh).Succeeded) return;
                var result = new Mesh { name = target.Mesh.name };
                mesh.ToMesh(result);
                if (!target.Replace(result, "Fix Mesh", out string problem))
                {
                    DestroyImmediate(result);
                    ShowNotification(new GUIContent(problem));
                    return;
                }
            }
            Analyse(false);
        }

        void Highlights(AgesMesh mesh)
        {
            var shown = mesh.ToMeshWithSourceIds(out var sourceVertex, out var sourceTriangle, Allocator.TempJob);
            using (sourceVertex)
            using (sourceTriangle)
            {
                var positions = shown.vertices;
                var edges = new Dictionary<long, (int a, int b, int count)>();
                var bad = new List<Vector3>();
                int at = 0;
                for (int s = 0; s < shown.subMeshCount; s++)
                {
                    var t = shown.GetTriangles(s);
                    for (int i = 0; i + 2 < t.Length; i += 3, at++)
                    {
                        for (int e = 0; e < 3; e++)
                        {
                            int a = t[i + e], b = t[i + (e + 1) % 3];
                            int va = sourceVertex[a], vb = sourceVertex[b];
                            long key = va < vb ? ((long)va << 32) | (uint)vb : ((long)vb << 32) | (uint)va;
                            edges.TryGetValue(key, out var edge);
                            edges[key] = (a, b, edge.count + 1);
                        }
                        Vector3 p0 = positions[t[i]], p1 = positions[t[i + 1]], p2 = positions[t[i + 2]];
                        float longest = Mathf.Max((p1 - p0).sqrMagnitude, Mathf.Max((p2 - p1).sqrMagnitude, (p0 - p2).sqrMagnitude));
                        if (Vector3.Cross(p1 - p0, p2 - p0).magnitude <= 1e-6f * longest && bad.Count < MaxDrawn)
                        {
                            bad.Add(p0); bad.Add(p1);
                            bad.Add(p1); bad.Add(p2);
                            bad.Add(p2); bad.Add(p0);
                        }
                    }
                }
                var open = new List<Vector3>();
                foreach (var edge in edges.Values)
                {
                    if (edge.count != 1 || open.Count >= MaxDrawn) continue;
                    open.Add(positions[edge.a]);
                    open.Add(positions[edge.b]);
                }
                _openEdges = open.ToArray();
                _degenerate = bad.ToArray();
                _highlightText.text = _openEdges.Length + _degenerate.Length == 0
                    ? "Nothing to highlight."
                    : $"Red: {_openEdges.Length / 2} open edges. Yellow: {_degenerate.Length / 6} sliver triangles.";
            }
            DestroyImmediate(shown);
        }

        void OnScene(SceneView view)
        {
            if (!_highlight || Event.current.type != EventType.Repaint) return;
            var target = MeshTarget.From(_target);
            if (target == null || !target.InScene || target.Mesh != _analysed) return;
            using (new Handles.DrawingScope(new Color(1f, 0.25f, 0.2f), target.LocalToWorld))
            {
                for (int i = 0; i + 1 < _openEdges.Length; i += 2) Handles.DrawAAPolyLine(4f, _openEdges[i], _openEdges[i + 1]);
            }
            if (_degenerate.Length == 0) return;
            using (new Handles.DrawingScope(new Color(1f, 0.85f, 0.2f), target.LocalToWorld))
                Handles.DrawLines(_degenerate);
        }
    }
}
