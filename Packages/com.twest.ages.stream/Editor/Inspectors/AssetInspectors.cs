// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor
{
    /// <summary>Top-down sketch of each grid: one cell and the loading range around a source.</summary>
    internal sealed class GridDiagram : VisualElement
    {
        float _cell, _range;

        public GridDiagram()
        {
            style.width = style.height = 72;
            style.marginRight = 6;
            style.flexShrink = 0;
            generateVisualContent += Draw;
        }

        public void Set(float cell, float range)
        {
            _cell = cell;
            _range = range;
            MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext context)
        {
            if (!(_cell > 0) || !(_range > 0)) return;
            var p = context.painter2D;
            var centre = contentRect.center;
            float scale = contentRect.width * 0.48f / Mathf.Max(_range, _cell);
            float c = _cell * scale;
            p.strokeColor = CellColors.Off;
            p.lineWidth = 1;
            for (int x = -3; x <= 3 && c > 3; x++)
            {
                float at = centre.x + x * c, ay = centre.y + x * c;
                p.BeginPath();
                if (at >= 0 && at <= contentRect.width) { p.MoveTo(new Vector2(at, 0)); p.LineTo(new Vector2(at, contentRect.height)); }
                if (ay >= 0 && ay <= contentRect.height) { p.MoveTo(new Vector2(0, ay)); p.LineTo(new Vector2(contentRect.width, ay)); }
                p.Stroke();
            }
            p.strokeColor = CellColors.Busy;
            p.lineWidth = 1.5f;
            p.BeginPath();
            p.Arc(centre, _range * scale, 0, 360);
            p.Stroke();
            p.fillColor = CellColors.Ok;
            p.BeginPath();
            p.Arc(centre, 2.5f, 0, 360);
            p.Fill();
        }
    }

    [CustomEditor(typeof(StreamingSettings))]
    [CanEditMultipleObjects]
    internal sealed class StreamingSettingsEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var grids = new AgesSection("Grids", "stream.settings.grids");
            grids.Add(Field("grids"));
            var diagrams = new VisualElement();
            diagrams.AddToClassList("ages-row");
            diagrams.AddToClassList("ages-wrap");
            grids.Add(diagrams);
            body.Add(grids);
            var settings = (StreamingSettings)target;
            Action draw = () =>
            {
                diagrams.Clear();
                foreach (var g in settings.grids)
                {
                    var card = new VisualElement();
                    card.AddToClassList("ages-card");
                    var diagram = new GridDiagram();
                    diagram.Set(g.cellSize, g.loadingRange);
                    card.Add(diagram);
                    var text = new Label($"{g.name}: {g.cellSize:0.#} m cells\n{g.loadingRange:0.#} m range" + (g.isProxyGrid ? " (proxy)" : ""));
                    text.AddToClassList("ages-muted");
                    card.Add(text);
                    diagrams.Add(card);
                }
            };
            draw();
            body.TrackSerializedObjectValue(serializedObject, _ => draw());

            var proxies = new AgesSection("Proxy layers", "stream.settings.proxies");
            proxies.Add(Field("proxyLayers"));
            body.Add(proxies);

            var general = new AgesSection("Splitting", "stream.settings.split");
            general.Add(Field("defaultGrid"));
            general.Add(Field("boundsMode"));
            general.Add(Field("layerLogicAll", "Cells need all their layers"));
            general.Add(Field("loaderMode"));
#if !AGES_STREAM_ADDRESSABLES
            general.Add(new HelpBox("Addressables mode needs the com.unity.addressables package, which is not installed.", HelpBoxMessageType.Info));
#endif
            var folder = new VisualElement();
            folder.AddToClassList("ages-row");
            var path = Field("outputFolder");
            path.AddToClassList("ages-grow");
            folder.Add(path);
            folder.Add(new Button(PickFolder) { text = "…", tooltip = "Choose a folder under Assets" });
            general.Add(folder);
            body.Add(general);

            body.Add(new Button(() => SceneSplitterWindow.Open(1).Pick(null, settings)) { text = "Split a scene with these settings…" });
        }

        void PickFolder()
        {
            string full = EditorUtility.OpenFolderPanel("Output folder", Ages.EditorKit.AgesPaths.Ensure(Ages.EditorKit.AgesPaths.Shared("Streaming")), "");
            string data = Application.dataPath;
            if (string.IsNullOrEmpty(full) || !full.StartsWith(data)) return;
            serializedObject.FindProperty("outputFolder").stringValue = "Assets" + full.Substring(data.Length);
            serializedObject.ApplyModifiedProperties();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => StreamingValidation.Settings((StreamingSettings)target);
    }

    [CustomEditor(typeof(StreamLayer))]
    [CanEditMultipleObjects]
    internal sealed class StreamLayerEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("layerName", "Name"));
            var layer = (StreamLayer)target;
            var id = new Label();
            id.AddToClassList("ages-muted");
            body.Add(id);
            body.Add(Field("parent", "Parent layer"));
            body.Add(Field("initialState", "Initial state"));
            body.Add(Field("priority"));

            var members = new VisualElement();
            members.AddToClassList("ages-row");
            var count = new Label();
            count.AddToClassList("ages-grow");
            members.Add(count);
            var select = new Button(() => Selection.objects = Members(layer).Select(m => (Object)m.gameObject).ToArray()) { text = "Select" };
            members.Add(select);
            body.Add(members);
            Action refresh = () =>
            {
                id.text = string.IsNullOrEmpty(layer.layerName) ? "No name id yet" : $"Name id 0x{layer.NameId:x8}";
                int n = Members(layer).Count();
                count.text = $"Members in open scenes: {n}";
                select.SetEnabled(n > 0);
            };
            refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => refresh());
        }

        static IEnumerable<StreamLayerMember> Members(StreamLayer layer) =>
            Object.FindObjectsByType<StreamLayerMember>(FindObjectsInactive.Include).Where(m => m.layers.Contains(layer));

        protected override IEnumerable<AgesIssue> Validate(Object target) => StreamingValidation.Layer((StreamLayer)target);
    }

    [CustomEditor(typeof(StreamingLayout))]
    internal sealed class StreamingLayoutEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var layout = (StreamingLayout)target;
            body.Add(new HelpBox("Generated by the Scene Splitter: don't edit.", HelpBoxMessageType.Info));
            var stats = new StatsPanel();
            stats.Set("Cells", layout.cells.Count.ToString());
            stats.Set("Proxies", layout.proxies.Count.ToString());
            stats.Set("Layers", layout.layers.Count.ToString());
            foreach (var g in layout.cells.GroupBy(c => (c.grid, c.level)).OrderBy(g => g.Key.grid).ThenBy(g => g.Key.level))
            {
                string grid = g.Key.grid < layout.grids.Count ? layout.grids[g.Key.grid].name : g.Key.grid.ToString();
                stats.Set($"{grid}, level {(g.Key.level == int.MaxValue ? "always" : g.Key.level.ToString())}", $"{g.Count()} cells");
            }
            stats.Set("Cooked", StatsPanel.Bytes(layout.cookedLayout?.Length ?? 0), layout.IsCooked ? AgesStatus.Ok : AgesStatus.Error);
            stats.Set("Layout hash", layout.layoutHash.ToString("x16"));
            body.Add(stats);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() => SceneSplitterWindow.Open(1).Pick(null, ProxyBaker.FindSettings(layout), layout)) { text = "Open Scene Splitter" });
            row.Add(new Button(() => SceneSplitterWindow.Open(2).Pick(null, null, layout)) { text = "Build proxies…" });
            row.Add(new Button(StreamingDebuggerWindow.Open) { text = "Open debugger" });
            body.Add(row);

            var report = new AgesSection("Split report", "stream.layout.report", false);
            var text = new Label(layout.splitReport);
            text.AddToClassList("ages-mono");
            text.AddToClassList("ages-wrap-text");
            text.selection.isSelectable = true;
            report.Add(text);
            body.Add(report);

            var cells = new AgesSection("Cells", "stream.layout.cells");
            var shown = Enumerable.Range(0, layout.cells.Count).ToList();
            var list = new ListView { itemsSource = shown, fixedItemHeight = 18, selectionType = SelectionType.Single };
            list.style.height = 260;
            list.makeItem = () => { var l = new Label(); l.AddToClassList("ages-mono"); return l; };
            list.bindItem = (e, i) =>
            {
                var c = layout.cells[shown[i]];
                string grid = c.grid < layout.grids.Count ? layout.grids[c.grid].name : c.grid.ToString();
                ((Label)e).text = $"{c.key:x16}  {grid}  L{(c.level == int.MaxValue ? "∞" : c.level.ToString())}  ({c.coord.x}, {c.coord.y})";
            };
            list.selectionChanged += picked =>
            {
                foreach (int i in picked.OfType<int>())
                {
                    CellViewState.Selected.Clear();
                    CellViewState.Selected.Add(i);
                    EditorGUIUtility.PingObject(AssetDatabase.LoadAssetAtPath<SceneAsset>(layout.cells[i].scenePath));
                    SceneView.RepaintAll();
                }
            };
            var search = new ToolbarSearchField();
            search.RegisterValueChangedCallback(e =>
            {
                shown.Clear();
                shown.AddRange(Enumerable.Range(0, layout.cells.Count)
                    .Where(i => $"{layout.cells[i].key:x16} {layout.cells[i].scenePath}".IndexOf(e.newValue, StringComparison.OrdinalIgnoreCase) >= 0));
                list.RefreshItems();
            });
            cells.Add(search);
            cells.Add(list);
            body.Add(cells);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var layout = (StreamingLayout)target;
            if (!layout.IsCooked) yield return AgesIssue.Error("The layout has no cooked data: open Window > AGES > Streaming > Scene Splitter and split the scene again.", layout);
            string manifestPath = SplitManifest.PathFor(layout);
            if (!File.Exists(manifestPath)) yield break;
            var manifest = SplitManifest.Load(manifestPath);
            string source = AssetDatabase.GUIDToAssetPath(manifest.source ?? "");
            if (File.Exists(source) && Fnv64.OfFile(source).ToString("x16") != manifest.sourceHash)
                yield return AgesIssue.Warning($"Out of date: {Path.GetFileName(source)} changed after the split.", layout)
                    .WithFix("Re-split", () => SceneSplitterWindow.Open(1).Pick(
                        AssetDatabase.LoadAssetAtPath<SceneAsset>(source), ProxyBaker.FindSettings(layout), layout));
        }
    }
}
