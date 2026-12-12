// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.AudioMod.EditorTools
{
    /// <summary>Runs an Audio Analysis asset and plots one value of one row over time.</summary>
    public sealed class AudioAnalysisWindow : AgesWindow
    {
        protected override string SystemName => AudioModSystem.Name;
        protected override string SystemPackage => "com.twest.ages.audiomod";

        [SerializeField] AudioAnalysisAsset _asset;
        [SerializeField] int _row, _field;
        VisualElement _graph;
        Label _summary;

        [AgesTool("com.twest.ages.audiomod", "Audio Analysis", Description = "Offline analysis of a clip, plotted")]
        [MenuItem("Window/AGES/Audio Modulation/Audio Analysis")]
        public static void Open() => GetWindow<AudioAnalysisWindow>();

        void OnEnable() => titleContent = new GUIContent("Audio Analysis");

        protected override void BuildContent(VisualElement content)
        {
            var pick = new ObjectField("Analysis") { objectType = typeof(AudioAnalysisAsset), value = _asset };
            pick.RegisterValueChangedCallback(e => { _asset = e.newValue as AudioAnalysisAsset; Replot(); });
            content.Add(pick);
            content.Add(new Button(() => { if (_asset != null) { AgesUndo.Record(_asset, "Analyze Audio"); _asset.Analyze(); AgesUndo.Changed(_asset); Replot(); } }) { text = "Analyze" });

            var row = new IntegerField("Row") { value = _row };
            row.RegisterValueChangedCallback(e => { _row = e.newValue; Replot(); });
            content.Add(row);
            var field = new IntegerField("Value in row") { value = _field };
            field.RegisterValueChangedCallback(e => { _field = e.newValue; Replot(); });
            content.Add(field);

            _summary = new Label();
            content.Add(_summary);
            _graph = new VisualElement();
            _graph.style.flexGrow = 1;
            _graph.style.minHeight = 120;
            _graph.generateVisualContent += Draw;
            content.Add(_graph);
            Replot();
        }

        bool Selected => _asset != null && _asset.Entries > 0 && _row >= 0 && _row < _asset.Rows
            && _field >= 0 && _field < _asset.Stride;

        void Range(out float low, out float high)
        {
            low = float.MaxValue;
            high = float.MinValue;
            for (int i = 0; i < _asset.Entries; i++)
            {
                float v = _asset.Value(i, _row, _field);
                low = Math.Min(low, v);
                high = Math.Max(high, v);
            }
        }

        void Replot()
        {
            if (_summary == null) return;
            if (Selected)
            {
                Range(out float low, out float high);
                _summary.text = $"{_asset.Entries} entries of {_asset.Rows} x {_asset.Stride}, " +
                    $"{_asset.EntrySeconds * 1000.0:0.##} ms apart, from {low:0.###} to {high:0.###}";
            }
            else
            {
                _summary.text = _asset == null ? "Choose an Audio Analysis asset." : "No result for this row and value.";
            }
            _graph.MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext context)
        {
            if (!Selected) return;
            var area = _graph.contentRect;
            Range(out float low, out float high);
            float span = high > low ? high - low : 1f;
            var painter = context.painter2D;
            painter.strokeColor = new Color(0.4f, 0.75f, 1f);
            painter.lineWidth = 1f;
            painter.BeginPath();
            // One point per pixel at most: the largest value that falls on it.
            int points = Math.Min(_asset.Entries, Math.Max(2, (int)area.width));
            for (int p = 0; p < points; p++)
            {
                int first = (int)((long)p * _asset.Entries / points);
                int end = (int)((long)(p + 1) * _asset.Entries / points);
                float v = _asset.Value(first, _row, _field);
                for (int i = first + 1; i < end; i++) v = Math.Max(v, _asset.Value(i, _row, _field));
                var at = new Vector2(points > 1 ? area.width * p / (points - 1) : 0f,
                    area.height * (1f - (v - low) / span));
                if (p == 0) painter.MoveTo(at);
                else painter.LineTo(at);
            }
            painter.Stroke();
        }
    }
}
