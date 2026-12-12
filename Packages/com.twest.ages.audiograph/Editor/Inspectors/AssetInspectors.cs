// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Audiograph.EditorTools
{
    [CustomEditor(typeof(AgesAudioGraph))]
    [CanEditMultipleObjects]
    internal sealed class AudioGraphInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            if (!AssetDatabase.Contains(target)) return;
            header.Add(new Button(() => AssetDatabase.OpenAsset(target)) { text = "Open Graph" });
        }

        protected override void BuildBody(VisualElement body)
        {
            if (targets.Length > 1) return;
            var graph = (AgesAudioGraph)target;
            var stats = new StatsPanel();
            stats.Set("Output", graph.Channels == 0 ? "control only" : graph.Channels + " channel(s)");
            stats.Set("Plays", graph.OneShot ? "once (On Finished)" : "until stopped");
            stats.Set("Compiled size", StatsPanel.Bytes(graph.Blob.Length));
            body.Add(stats);
            body.Add(Vertices("Parameters", graph.Inputs));
            body.Add(Vertices("Outputs", graph.Outputs));
            if (graph.Buffers.Count > 0)
            {
                var buffers = new AgesSection("Audio buffers", "ages.audiograph.buffers");
                foreach (var buffer in graph.Buffers)
                {
                    var field = new ObjectField { value = buffer, objectType = typeof(AgesAudioBuffer) };
                    field.SetEnabled(false);
                    buffers.Add(field);
                }
                body.Add(buffers);
            }
        }

        static VisualElement Vertices(string title, IReadOnlyList<GraphVertex> vertices)
        {
            var section = new AgesSection($"{title} ({vertices.Count})", "ages.audiograph." + title);
            foreach (var v in vertices)
            {
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var name = new Label(v.name);
                name.AddToClassList("ages-grow");
                row.Add(name);
                var type = new Label(GraphCompiler.TypeName(v.type));
                type.AddToClassList("ages-muted");
                row.Add(type);
                section.Add(row);
            }
            return section;
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (((AgesAudioGraph)target).Blob.Length == 0)
                yield return AgesIssue.Error("The graph did not compile: open the Console for the node errors, fix them, then re-import the asset (right-click, Reimport).", target);
        }
    }

    [CustomEditor(typeof(AgesAudioBuffer))]
    [CanEditMultipleObjects]
    internal sealed class AudioBufferInspector : AgesInspector
    {
        StatsPanel _stats;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            _stats = new StatsPanel();
            body.Add(_stats);
            Describe();
            body.TrackSerializedObjectValue(serializedObject, _ => Describe());
        }

        void Describe()
        {
            var buffer = (AgesAudioBuffer)target;
            _stats.Set("Channels", buffer.Channels.ToString());
            _stats.Set("Sample rate", buffer.SampleRate + " Hz");
            _stats.Set("Length", buffer.SampleRate > 0 ? $"{(double)buffer.Frames / buffer.SampleRate:0.000} s" : "-");
            _stats.Set("Memory when playing", StatsPanel.Bytes(buffer.Frames * buffer.Channels * 4.0));
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var clip = ((AgesAudioBuffer)target).Clip;
            if (clip == null)
            {
                yield return AgesIssue.Info("No AudioClip: assign one, or fill the buffer from code with SetSamples.", target);
                yield break;
            }
            if (clip.loadType != AudioClipLoadType.DecompressOnLoad)
            {
                var issue = AgesIssue.Error("The clip's samples cannot be read: set Load Type to Decompress On Load.", clip);
                if (AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(clip)) is AudioImporter importer)
                    issue.WithFix("Set it", () =>
                    {
                        var settings = importer.defaultSampleSettings;
                        settings.loadType = AudioClipLoadType.DecompressOnLoad;
                        importer.defaultSampleSettings = settings;
                        importer.SaveAndReimport();
                    });
                yield return issue;
            }
        }
    }
}
