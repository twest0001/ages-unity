// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using Unity.GraphToolkit.Editor.GraphVisualization;
using UnityEditor;
using UnityEngine;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>
    /// Live values on an open graph window in Play mode: the level of every audio
    /// output and the value of every other node output of one playing voice (the
    /// selected source's, else the oldest). A voice has eight probe slots, so a
    /// larger graph is read eight outputs at a time, in turn.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the update hook stays across Play sessions
    internal static class LiveProbes
    {
        const int Slots = 8; // AGES_AG_MAX_PROBES
        const double Period = 0.1;

        struct Target
        {
            public Hash128 port;
            public ulong node;
            public int output;
            public bool trigger;
        }

        sealed class Watch : IDisposable
        {
            readonly AgesAudioGraph _graph;
            readonly byte[] _blob;
            readonly Context _context;
            readonly List<Target> _targets = new List<Target>();
            readonly AgesValue?[] _values = new AgesValue?[Slots];
            AgesVoice _voice;
            int _first;

            public bool Stale(AgesAudioGraph graph) => graph != _graph || !ReferenceEquals(graph.Blob, _blob);

            public Watch(AgesAudioGraph graph, AudioGraphAsset authored)
            {
                _graph = graph;
                _blob = graph.Blob;
                foreach (var node in authored.GetNodes().OfType<OpNode>())
                {
                    ulong uid = unchecked((ulong)GraphConverter.Uid(node.ID.ToString()));
                    int output = 0;
                    foreach (var port in node.GetOutputPorts())
                        _targets.Add(new Target
                        {
                            port = port.ID, node = uid, output = output++,
                            trigger = port.DataType == typeof(TriggerSignal),
                        });
                }
                _context = Registry.CreateVisualizationContext(authored.ID);
            }

            public void Dispose()
            {
                Follow(null);
                _context.Dispose();
            }

            public void Tick(AgesVoice voice)
            {
                if (!_context.IsValid || (!_context.IsGraphLoaded && !Force)) voice = null;
                if (voice != _voice)
                {
                    Follow(voice);
                    return; // values arrive with the next audio callbacks
                }
                if (_voice == null) return;
                for (int slot = 0; slot < Slots && slot < _targets.Count; slot++)
                    if (_values[slot] is AgesValue value) Show(_targets[(_first + slot) % _targets.Count], value);
                if (_targets.Count <= Slots) return;
                _first = (_first + Slots) % _targets.Count;
                Assign();
            }

            void Follow(AgesVoice voice)
            {
                if (_voice != null)
                {
                    _voice.Probed -= Receive;
                    for (int slot = 0; slot < Slots; slot++) _voice.Probe(slot, 0, 0);
                    if (_context.IsValid) _context.ClearAllVisualization();
                }
                _voice = voice;
                if (_voice == null) return;
                _voice.Probed += Receive;
                Assign();
            }

            void Assign()
            {
                for (int slot = 0; slot < Slots; slot++)
                {
                    _values[slot] = null;
                    if (slot >= _targets.Count) continue;
                    var target = _targets[(_first + slot) % _targets.Count];
                    _voice.Probe(slot, target.node, target.output);
                }
            }

            void Receive(int slot, AgesValue value)
            {
                if (slot >= 0 && slot < Slots) _values[slot] = value;
            }

            void Show(in Target target, AgesValue value)
            {
                string text = Text(value, target.trigger);
                Shown[target.port] = text;
                if (_context.IsGraphLoaded) _context.GetPortReference(target.port).SetPreview(text);
            }
        }

        static string Text(AgesValue value, bool trigger)
        {
            if (trigger) return value.Int > 0 ? "fired" : "-";
            if (value.Type != AgesAudiographH.AGES_AG_TYPE_AUDIO) return value.ToString();
            float peak = BitConverter.Int32BitsToSingle(unchecked((int)value.Bits));
            return peak > 1e-5f ? (20f * Mathf.Log10(peak)).ToString("0.0") + " dB" : "silent";
        }

        /// <summary>Probe even with no graph window open (the batch check).</summary>
        internal static bool Force;
        /// <summary>The last text shown on each probed port, by port id.</summary>
        internal static readonly Dictionary<Hash128, string> Shown = new Dictionary<Hash128, string>();

        static readonly Dictionary<AgesAudioGraph, Watch> s_Watches = new Dictionary<AgesAudioGraph, Watch>();
        static double s_Next;

        static LiveProbes()
        {
            EditorApplication.update += Update;
            EditorApplication.playModeStateChanged += state =>
            {
                if (state == PlayModeStateChange.ExitingPlayMode) Clear();
            };
        }

        static void Clear()
        {
            foreach (var watch in s_Watches.Values) watch.Dispose();
            s_Watches.Clear();
            Shown.Clear();
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying || EditorApplication.timeSinceStartup < s_Next) return;
            s_Next = EditorApplication.timeSinceStartup + Period;
            var world = AgesAudioGraphWorld.Existing;
            if (world == null || !world.IsAttached) return;

            var selected = Selection.activeGameObject != null
                ? Selection.activeGameObject.GetComponent<AgesAudioGraphSource>()?.Voice
                : null;
            var voices = new Dictionary<AgesAudioGraph, AgesVoice>();
            foreach (var voice in world.Voices.Where(v => v.IsAlive && v.Graph != null).OrderBy(v => v.ShimId))
                if (voice == selected || !voices.ContainsKey(voice.Graph)) voices[voice.Graph] = voice;

            // Graphs that stopped playing, or were reimported, start over.
            foreach (var graph in s_Watches.Keys.Where(g => !voices.ContainsKey(g) || s_Watches[g].Stale(g)).ToList())
            {
                s_Watches[graph].Dispose();
                s_Watches.Remove(graph);
            }
            foreach (var pair in voices)
            {
                if (!s_Watches.TryGetValue(pair.Key, out var watch))
                {
                    string path = AssetDatabase.GetAssetPath(pair.Key);
                    if (!path.EndsWith("." + AudioGraphAsset.AssetExtension, StringComparison.OrdinalIgnoreCase)) continue;
                    var authored = GraphDatabase.LoadGraph<AudioGraphAsset>(path);
                    if (authored == null) continue;
                    s_Watches.Add(pair.Key, watch = new Watch(pair.Key, authored));
                }
                watch.Tick(pair.Value);
            }
        }
    }
}
