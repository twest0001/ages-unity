// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Reflection;
using Unity.Collections;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor.Validation
{
    /// <summary>One flight through a split demo with a fixed 1/60 s step, and what it measured.</summary>
    internal sealed class FlightRun
    {
        public const int Ticks = 9000;
        const int Grace = 120; // 2 s
        const float Dt = 1f / 60f;

        public ulong commandHash;
        public int commands, loads;
        public int coverageMisses, unloadMisses, proxyHoles, maxInFlight;
        public int coverageChecked, proxyChecked;
        public readonly List<float> executorMs = new List<float>();
        public int blockingTicks;
        public bool layerEventActivated, layerNightFollowed, layerBothUnloaded, layerNightCapped = true;
        public int eventCells, nightCells;
        public bool swapped;
        public double seconds;
        public readonly List<string> notes = new List<string>();

        /// <param name="unbudgeted">
        /// Runs the executor without its wall-clock budget, so which tick a cell activates in no
        /// longer depends on timing. Needed to compare command logs between runs (a hot-swap makes
        /// the next frames slower, which would move activations by a tick under the 2 ms budget).
        /// </param>
        public static FlightRun Fly(IStreamingDemo demo, StreamingDemo d, SplitResult split, int swapAtTick = -1, bool unbudgeted = false)
        {
            var run = new FlightRun();
            var clock = Stopwatch.StartNew();
            var scene = EditorSceneManager.OpenScene(split.persistentScenePath, OpenSceneMode.Single);
            var world = Object.FindFirstObjectByType<StreamingWorld>();
            var sources = Object.FindObjectsByType<StreamingSource>()
                .OrderBy(s => s.name, StringComparer.Ordinal).ToList();
            // Sources register in OnEnable, which Edit mode does not call.
            foreach (var s in sources) Call(s, "OnEnable");
            var layout = world.layout;
            var loader = new LatencyCellLoader(new SceneCellLoader(layout.cells));
            world.CustomLoader = loader;
            if (unbudgeted) world.executionBudgetMs = float.PositiveInfinity;
            demo.Move(scene, 0);
            NativeArray<AgesStreamCellRuntime> cells = default;
            var hash = Fnv64.New();
            int tick = 0;
            void OnCommands(IReadOnlyList<AgesStreamCommand> list)
            {
                foreach (var c in list)
                {
                    hash.Add(tick);
                    hash.Add((int)c.op);
                    hash.Add((int)c.index);
                    hash.Add((int)c.flags);
                    run.commands++;
                }
            }
            try
            {
                world.Create();
                world.CommandsIssued += OnCommands;
                cells = new NativeArray<AgesStreamCellRuntime>(layout.cells.Count, Allocator.Persistent);

                var proxied = new HashSet<int>(layout.proxies.Select(p => p.sourceCell));
                var wantedSince = Fill(layout.cells.Count);
                var farSince = Fill(layout.cells.Count);
                var holeSince = Fill(layout.cells.Count);
                var missed = new HashSet<(int, int)>();

                int eventLayer = world.LayerIndex(d.eventLayer), nightLayer = world.LayerIndex(d.nightLayer);
                int on = Mathf.RoundToInt(d.layerTime / Dt) - 240, off = on + 540;
                run.eventCells = layout.cells.Count(c => c.layers.Contains(eventLayer));
                run.nightCells = layout.cells.Count(c => c.layers.Contains(nightLayer));
                bool eventOk = true, nightOk = true, offOk = true, eventSeen = false, nightSeen = false;
                float proxyRange = layout.grids.Where(g => g.isProxyGrid).Select(g => g.loadingRange).DefaultIfEmpty(0).Min();

                for (tick = 0; tick < Ticks; tick++)
                {
                    demo.Move(scene, tick * Dt);
                    if (tick == on) world.SetLayerState(eventLayer, StreamLayerState.Activated);
                    if (tick == off) world.SetLayerState(eventLayer, StreamLayerState.Unloaded);
                    if (tick == swapAtTick)
                    {
                        int before = HotSwap.History.Count;
                        HotSwap.Request("stream");
                        HotSwap.ProcessPending();
                        run.swapped = HotSwap.History.Count > before && HotSwap.History[HotSwap.History.Count - 1].Succeeded;
                    }
                    world.Tick(Dt);

                    var result = world.LastResult;
                    var stats = world.ExecutorStats;
                    if (stats.blocking || world.IsBlocking) run.blockingTicks++;
                    else
                    {
                        run.executorMs.Add(stats.milliseconds);
                        run.maxInFlight = Math.Max(run.maxInFlight, (int)result.loads_in_flight);
                    }

                    world.ReadCells(cells);
                    var camera = world.LastSources.Count > 0 ? Position(world.LastSources[0]) : Vector3.zero;
                    foreach (var s in sources)
                        if (s.targetState == StreamTargetState.Activated) camera = s.transform.position;

                    int eventState = (int)world.GetLayerState(eventLayer), nightState = (int)world.GetLayerState(nightLayer);
                    for (int i = 0; i < layout.cells.Count; i++)
                    {
                        var c = layout.cells[i];
                        var grid = layout.grids[c.grid];
                        var state = world.GetCellState(i);
                        bool allowed = c.layers.Length == 0 ||
                                       c.layers.Any(l => (int)world.GetLayerState(l) == AgesStreamH.AGES_STREAM_ACTIVATED);
                        float distance = Distance(c.bounds, camera);
                        float nearest = distance;
                        foreach (var s in sources) nearest = Mathf.Min(nearest, Distance(c.bounds, s.transform.position));

                        // coverage: close to the camera => active within 2 s.
                        bool near = !grid.isProxyGrid && allowed && distance <= 0.75f * grid.loadingRange;
                        if (near) run.coverageChecked++;
                        if (Late(wantedSince, i, tick, near && state != StreamLayerState.Activated) && missed.Add((0, i))) run.coverageMisses++;

                        // unload: far from every source => gone within 2 s.
                        bool far = nearest > grid.loadingRange * 1.1f + grid.cellSize;
                        if (Late(farSince, i, tick, far && state != StreamLayerState.Unloaded) && missed.Add((1, i))) run.unloadMisses++;

                        // proxies: in proxy range => active or stood in for.
                        bool covered = state == StreamLayerState.Activated ||
                                       (cells[i].flags & AgesStreamH.AGES_STREAM_CELLRT_PROXY_SHOWN) != 0;
                        bool inRange = tick >= 600 && !grid.isProxyGrid && allowed && proxied.Contains(i) &&
                                       distance <= proxyRange - grid.cellSize;
                        if (inRange) run.proxyChecked++;
                        if (Late(holeSince, i, tick, inRange && !covered) && missed.Add((2, i))) run.proxyHoles++;

                        // layers
                        bool isEvent = c.layers.Contains(eventLayer), isNight = c.layers.Contains(nightLayer);
                        if (!isEvent && !isNight) continue;
                        if (tick < on && state != StreamLayerState.Unloaded && isNight) run.layerNightCapped = false;
                        if (tick >= on + Grace && tick < off && distance <= 0.75f * grid.loadingRange)
                        {
                            if (isEvent) { eventSeen = true; eventOk &= state == StreamLayerState.Activated; }
                            else { nightSeen = true; nightOk &= state == StreamLayerState.Activated; }
                        }
                        if (tick >= off + Grace) offOk &= state == StreamLayerState.Unloaded;
                    }
                    if (tick > off + 1 && (eventState != 0 || nightState != 0)) offOk = false;
                }
                run.layerEventActivated = eventSeen && eventOk;
                run.layerNightFollowed = nightSeen && nightOk;
                run.layerBothUnloaded = offOk;
                run.loads = loader.Loads;
                run.commandHash = hash.value;
            }
            finally
            {
                if (cells.IsCreated) cells.Dispose();
                world.CommandsIssued -= OnCommands;
                world.Shutdown();
                foreach (var s in sources) Call(s, "OnDisable");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                run.seconds = clock.Elapsed.TotalSeconds;
            }
            return run;
        }

        public float Percentile(float p)
        {
            if (executorMs.Count == 0) return 0;
            var sorted = executorMs.OrderBy(x => x).ToList();
            return sorted[Mathf.Clamp(Mathf.CeilToInt(p * sorted.Count) - 1, 0, sorted.Count - 1)];
        }

        static int[] Fill(int n) => Enumerable.Repeat(-1, n).ToArray();

        // True once `bad` has held for more than the grace period.
        static bool Late(int[] since, int i, int tick, bool bad)
        {
            if (!bad) { since[i] = -1; return false; }
            if (since[i] < 0) since[i] = tick;
            return tick - since[i] > Grace;
        }

        static float Distance(Bounds b, Vector3 p)
        {
            float dx = Mathf.Max(b.min.x - p.x, 0, p.x - b.max.x), dz = Mathf.Max(b.min.z - p.z, 0, p.z - b.max.z);
            return Mathf.Sqrt(dx * dx + dz * dz);
        }

        static Vector3 Position(in AgesStreamSource s) => new Vector3(s.position.x, s.position.y, s.position.z);

        internal static void Call(StreamingSource source, string method) =>
            typeof(StreamingSource).GetMethod(method, BindingFlags.Instance | BindingFlags.NonPublic)?.Invoke(source, null);
    }
}
