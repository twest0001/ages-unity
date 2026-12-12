// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>Bakes every selected texture graph to PNG.</summary>
    [AgesCapture(520, 420, Name = "texgraph-export")]
    public sealed class TextureGraphExportWindow : AgesWindow
    {
        protected override string SystemName => TextureGraphSystem.Name;
        protected override string SystemPackage => "com.twest.ages.texgraph";
        protected override string DocsUrl => "Packages/com.twest.ages.texgraph/Documentation~/index.md";

        VisualElement _log;

        [AgesTool("com.twest.ages.texgraph", "Texture Graph Export", Description = "Bake texture graphs to PNG")]
        [MenuItem("Window/AGES/Texture Graph/Export")]
        public static void Open() => GetWindow<TextureGraphExportWindow>();

        void OnEnable() => titleContent = new GUIContent("Texture Graph Export");

        protected override void BuildContent(VisualElement content)
        {
            Toolbar.Add(new Button(BakeSelected) { text = "Bake Selected" });
            var hint = new Label("Select texture graphs in the Project window, then bake. PNGs are written next to each graph. Baking runs in the background: follow it in Window > General > Background Tasks.");
            hint.style.whiteSpace = WhiteSpace.Normal;
            content.Add(hint);
            var scroll = new ScrollView { style = { flexGrow = 1 } };
            _log = new VisualElement();
            scroll.Add(_log);
            content.Add(scroll);
        }

        void BakeSelected()
        {
            _log.Clear();
            var graphs = new List<TextureGraphAsset>();
            foreach (var o in Selection.objects)
                if (o is TextureGraphAsset graph) graphs.Add(graph);
            if (graphs.Count == 0)
            {
                _log.Add(new Label("No texture graph is selected."));
                return;
            }
            if (_progressId != 0 && Progress.Exists(_progressId)) Progress.Remove(_progressId);
            _queue = new Queue<TextureGraphAsset>(graphs);
            _total = graphs.Count;
            _progressId = Progress.Start("Baking texture graphs", null, Progress.Options.None);
            Progress.RegisterCancelCallback(_progressId, () => { _queue?.Clear(); return true; });
            EditorApplication.update -= BakeStep;
            EditorApplication.update += BakeStep;
        }

        // One graph per editor tick: the editor keeps responding and the Background Tasks
        // window shows (and can cancel) the bake.
        void BakeStep()
        {
            if (_queue == null || _queue.Count == 0)
            {
                EditorApplication.update -= BakeStep;
                if (_progressId != 0 && Progress.Exists(_progressId)) Progress.Remove(_progressId);
                _progressId = 0;
                return;
            }
            var graph = _queue.Dequeue();
            Progress.Report(_progressId, (float)(_total - _queue.Count - 1) / _total, graph != null ? graph.name : "");
            try
            {
                if (graph != null)
                    TextureGraphBake.Bake(graph, message => _log?.Add(new Label($"{graph.name}: {message}")));
            }
            catch (System.Exception e)
            {
                _log?.Add(new Label($"{(graph != null ? graph.name : "?")}: failed, {e.Message}"));
            }
            if (_queue.Count == 0) Progress.Report(_progressId, 1f);
        }

        void OnDisable()
        {
            EditorApplication.update -= BakeStep;
            if (_progressId != 0 && Progress.Exists(_progressId)) Progress.Remove(_progressId);
            _progressId = 0;
        }

        Queue<TextureGraphAsset> _queue;
        int _total;
        int _progressId;
    }
}
