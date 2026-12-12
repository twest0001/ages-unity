// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using Unity.GraphToolkit.Editor.GraphVisualization;
using Unity.Scripting.LifecycleManagement;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    /// <summary>What one graph node did in the generator being watched.</summary>
    internal struct NodeStatus
    {
        public int nodeIndex;
        public int state;
        public uint executions, cacheHits, culled;
        public double milliseconds;
        public ulong elements;
        public bool failed;
    }

    /// <summary>
    /// Which generator the graph window and the debug windows watch, and its per-node
    /// numbers. Node badges, port previews and the profiler read from here.
    /// </summary>
    [NoAutoStaticsCleanup]
    internal static class GraphDebug
    {
        const string EnabledKey = "Ages.Pcg.LiveDebug";

        sealed class Snapshot
        {
            public double time;
            public AgesPcgGeneratorInfo info;
            public ulong handle;
            public Dictionary<uint, AgesPcgNodeStat> stats;
        }

        static readonly Dictionary<ProceduralGraphAsset, ProceduralGenerator> s_Pinned = new Dictionary<ProceduralGraphAsset, ProceduralGenerator>();
        static readonly Dictionary<ProceduralGenerator, Snapshot> s_Cache = new Dictionary<ProceduralGenerator, Snapshot>();
        static readonly Dictionary<Hash128, Context> s_Contexts = new Dictionary<Hash128, Context>();
        static readonly Dictionary<Graph, ProceduralGraphAsset> s_Assets = new Dictionary<Graph, ProceduralGraphAsset>();

        static readonly HashSet<(ulong generator, int node)> s_Failed = new HashSet<(ulong, int)>();

        public static event Action TargetChanged;

        /// <summary>The world reported that a node failed in some cell.</summary>
        public static void NoteError(AgesPcgGenerator generator, uint node) => s_Failed.Add((generator.id, (int)node));

        public static bool Enabled
        {
            get => EditorPrefs.GetBool(EnabledKey, true);
            set
            {
                EditorPrefs.SetBool(EnabledKey, value);
                if (!value)
                    foreach (var context in s_Contexts.Values)
                        if (context.IsValid) context.ClearAllVisualization();
            }
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            AssemblyReloadEvents.beforeAssemblyReload += () =>
            {
                foreach (var context in s_Contexts.Values) context.Dispose();
                s_Contexts.Clear();
            };
        }

        /// <summary>The imported asset behind an open graph, or null.</summary>
        public static ProceduralGraphAsset AssetOf(Graph graph)
        {
            if (graph == null) return null;
            if (s_Assets.TryGetValue(graph, out var asset) && asset != null) return asset;
            string path = GraphDatabase.GetGraphAssetPath(graph);
            asset = string.IsNullOrEmpty(path) ? null : AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
            if (asset != null) s_Assets[graph] = asset;
            return asset;
        }

        public static IEnumerable<ProceduralGenerator> Generators(ProceduralGraphAsset graph) =>
            Object.FindObjectsByType<ProceduralGenerator>(FindObjectsInactive.Exclude)
                  .Where(g => graph == null || g.graph == graph)
                  .OrderBy(g => g.name, StringComparer.Ordinal);

        /// <summary>The pinned generator, else the selected one, else the first using the graph.</summary>
        public static ProceduralGenerator Target(ProceduralGraphAsset graph)
        {
            if (graph == null) return null;
            if (s_Pinned.TryGetValue(graph, out var pinned) && pinned != null && pinned.graph == graph) return pinned;
            var selected = Selection.activeGameObject != null
                ? Selection.activeGameObject.GetComponentInParent<ProceduralGenerator>()
                : null;
            if (selected != null && selected.graph == graph) return selected;
            return Generators(graph).FirstOrDefault();
        }

        public static void Pin(ProceduralGraphAsset graph, ProceduralGenerator generator)
        {
            if (graph == null) return;
            s_Pinned[graph] = generator;
            TargetChanged?.Invoke();
        }

        static Snapshot Read(ProceduralGenerator generator)
        {
            double now = EditorApplication.timeSinceStartup;
            if (s_Cache.TryGetValue(generator, out var snapshot) && now - snapshot.time < 0.25) return snapshot;
            if (!Inspection.TryResolve(generator, out var world, out var handle) || !world.TryGetInfo(generator, out var info))
                return null;
            var stats = new Dictionary<uint, AgesPcgNodeStat>();
            foreach (var stat in Inspection.Stats(handle)) stats[stat.node_index] = stat;
            // A generation without errors clears what earlier ones reported.
            if (info.error_count == 0) s_Failed.RemoveWhere(f => f.generator == handle.id);
            snapshot = new Snapshot { time = now, info = info, handle = handle.id, stats = stats };
            s_Cache[generator] = snapshot;
            return snapshot;
        }

        public static bool TryGet(ProceduralGraphAsset graph, Hash128 node, out NodeStatus status)
        {
            status = default;
            int index = Inspection.NodeIndex(graph, node);
            if (index < 0) return false;
            var target = Target(graph);
            if (target == null) return false;
            var snapshot = Read(target);
            if (snapshot == null) return false;
            status.nodeIndex = index;
            status.state = snapshot.info.state;
            status.failed = s_Failed.Contains((snapshot.handle, index));
            if (snapshot.stats.TryGetValue((uint)index, out var stat))
            {
                status.executions = stat.executions;
                status.cacheHits = stat.cache_hits;
                status.culled = stat.culled;
                status.milliseconds = stat.total_ns / 1e6;
                status.elements = stat.elements_out;
            }
            return true;
        }

        /// <summary>The visualization context of an open graph, or null when no window shows it.</summary>
        public static Context ContextOf(Graph graph) => graph == null ? null : ContextOf(graph.ID);

        public static Context ContextOf(Hash128 id)
        {
            if (id == default) return null;
            if (!s_Contexts.TryGetValue(id, out var context) || !context.IsValid)
            {
                context = Registry.CreateVisualizationContext(id);
                if (context == null) return null;
                context.PortPreviewEnabled = true;
                context.NodeCustomizationEnabled = true;
                s_Contexts[id] = context;
            }
            return context.IsGraphLoaded ? context : null;
        }

        /// <summary>Pulses a node in the graph window (profiler and inspector clicks).</summary>
        public static void Highlight(Hash128 graph, Hash128 node)
        {
            var context = ContextOf(graph);
            if (context != null) context.Motion.Play(context.GetNodeReference(node), 1f);
        }

        public static void StopHighlight(Hash128 graph, Hash128 node)
        {
            var context = ContextOf(graph);
            if (context != null) context.Motion.Stop(context.GetNodeReference(node));
        }
    }
}
