// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>update_range over the candidates of one update_begin, 64 per batch.</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct StreamRangeJob : IJobParallelFor
    {
        public const int BatchSize = 64;
        public AgesStreamWorld World;
        public int Count;
        [NativeDisableParallelForRestriction] public NativeArray<int> Error;

        public void Execute(int batch)
        {
            ref var slot = ref StreamShared.Slot.Data;
            int begin = batch * BatchSize;
            int end = Unity.Mathematics.math.min(Count, begin + BatchSize);
            // worker_index must be below the host's worker_count(), which the loader's default host reports as 1.
            int r = slot.api.update_range(slot.ctx, World, (uint)begin, (uint)end, 0u);
            if (r < 0) Error[0] = r;
        }
    }

    /// <summary>
    /// One streaming root: owns a native world for a cooked layout, feeds it the
    /// streaming sources each frame and runs the commands it returns. Put it in the
    /// persistent scene. In Play Mode it creates itself and ticks after LateUpdate;
    /// in Edit Mode, <see cref="Create"/> and <see cref="Tick"/> drive it by hand.
    /// The world survives a script reload and a hot-swap, and is destroyed with this
    /// component.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/World Streaming/Streaming World")]
    [DisallowMultipleComponent]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingWorld.png")]
    public sealed unsafe partial class StreamingWorld : MonoBehaviour
    {
        const int MaxSources = 64, MaxShapes = 256;

        [Tooltip("Generated layout asset describing the cells, grids and layers to stream.")]
        public StreamingLayout layout;
        [Tooltip("Limits and thresholds for how cells are loaded, activated and unloaded.")]
        public StreamingConfig config = new StreamingConfig();
        [Tooltip("Load cells as scenes or as Addressables.")]
        public CellLoaderMode loaderMode = CellLoaderMode.Scenes;
        [Min(0f), AgesUnit("ms"), Tooltip("Milliseconds per frame spent activating cells and showing proxies.")]
        public float executionBudgetMs = 2f;
        [Tooltip("With no enabled StreamingSource, stream around Camera.main.")]
        public bool cameraFallback = true;
        [Tooltip("Tick from the player loop in Play Mode. Off = call Tick yourself.")]
        public bool autoUpdate = true;
        [Tooltip("While the library says loading must block: lift its budgets and raise Unity's loading priority.")]
        public bool waitOnBlocking = true;
        [Tooltip("Set while over frame budget: only blocking cells are activated.")]
        public bool lowPerformance;

        // No [SerializeField]: these are carried across a script reload, never saved.
        ulong _world;
        ulong _layoutId;
        double _time;
        int _ticks;
        bool _blocking;
        int _savedPriority = -1;
        int[] _cellState;
        CellLoaderState _loaderState;
        List<QueuedCommand> _queue;
        int[] _requestedLayers; // -1 = never set: the layer's initial state

        [NonSerialized] ICellLoader _loader;
        [NonSerialized] ICellLoader _customLoader;
        [NonSerialized] CommandExecutor _executor;
        [NonSerialized] ProxyRegistry _proxies;
        [NonSerialized] Dictionary<ulong, int> _cellByKey;
        [NonSerialized] bool _configDirty;
        NativeArray<AgesStreamSource> _sources;
        NativeArray<AgesStreamShape> _shapes;
        NativeArray<AgesStreamCommand> _commands;
        NativeArray<AgesStreamCellReport> _reportArray;
        NativeArray<int> _jobError;
        uint _maxCommands;

        readonly List<AgesStreamSource> _sourceList = new List<AgesStreamSource>();
        readonly List<AgesStreamShape> _shapeList = new List<AgesStreamShape>();
        readonly List<AgesStreamCellReport> _reports = new List<AgesStreamCellReport>();
        readonly List<AgesStreamCommand> _lastCommands = new List<AgesStreamCommand>();
        readonly List<int> _activated = new List<int>();
        readonly List<int> _unloaded = new List<int>();

        static readonly List<StreamingWorld> s_Live = new List<StreamingWorld>();
        /// <summary>Components that own a world right now; what debuggers list.</summary>
        public static IReadOnlyList<StreamingWorld> Live => s_Live;
        static bool s_Quitting;

        public event Action<int, CellEntry> CellActivated;
        public event Action<int, CellEntry> CellUnloaded;
        public event Action<bool> OnBlockingChanged;
        /// <summary>The commands of one tick, in order, before they run.</summary>
        public event Action<IReadOnlyList<AgesStreamCommand>> CommandsIssued;
        /// <summary>After a hot-swap or script reload: the number of cells re-reported.</summary>
        public event Action<int> Resynced;

        public bool IsCreated => _world != 0;
        public AgesStreamWorld Handle => new AgesStreamWorld { id = _world };
        public bool IsBlocking => _blocking;
        public AgesStreamFrameResult LastResult { get; private set; }
        public IReadOnlyList<AgesStreamCommand> LastCommands => _lastCommands;
        public IReadOnlyList<AgesStreamSource> LastSources => _sourceList;
        public IReadOnlyList<AgesStreamShape> LastShapes => _shapeList;
        public ExecutorStats ExecutorStats => _executor != null ? _executor.Stats : default;
        public int LastResyncCount { get; private set; }
        static SystemHandle<AgesStreamApi> System => StreamSystem.Handle;

        /// <summary>Replaces the scene / Addressables loader. Set before the world is created.</summary>
        public ICellLoader CustomLoader { set => _customLoader = value; }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void ResetQuitting()
        {
            s_Quitting = false;
            Application.quitting -= OnQuitting;
            Application.quitting += OnQuitting;
        }

        static void OnQuitting() => s_Quitting = true;

        // ---- lifetime -------------------------------------------------------------

        void OnEnable()
        {
            if (!IsCreated) return;
            if (_loader == null) Attach(); // a script reload dropped everything managed
            else Register();
        }

        // Start, not OnEnable: a script that adds this component can still set the fields.
        void Start()
        {
            if (Application.isPlaying && !IsCreated && layout != null && layout.IsCooked) Create();
        }

        void OnDisable()
        {
            s_Live.Remove(this);
            ReleaseScratch();
        }

        void OnDestroy() => Shutdown();

        void OnValidate() => _configDirty = IsCreated;

        public void Create()
        {
            if (IsCreated) return;
            if (layout == null || !layout.IsCooked)
                throw new InvalidOperationException($"{name}: the StreamingWorld needs a cooked StreamingLayout");
            StreamSystem.Open();
            System.Complete();
            _layoutId = layout.layoutHash != 0 ? layout.layoutHash : StreamingNative.HashLayout(layout.cookedLayout);
            StreamSystem.AddLayout(_layoutId, layout.cookedLayout);
            try
            {
                var cfg = BuildConfig();
                var desc = new AgesStreamWorldDesc
                {
                    size = (uint)sizeof(AgesStreamWorldDesc),
                    version = 1,
                    layout_asset_id = _layoutId,
                    config = &cfg,
                };
                AgesStreamWorld world;
                int r = System.Api.world_create(System.Context, &desc, &world);
                AgesHost.DrainLog();
                AgesCore.Check(r, "world_create");
                _world = world.id;
                var info = Info;
                if (info.cell_count != layout.cells.Count || info.proxy_count != layout.proxies.Count)
                    throw new InvalidOperationException(
                        $"{layout.name}: the cooked blob has {info.cell_count} cells and {info.proxy_count} proxies, the asset " +
                        $"lists {layout.cells.Count} and {layout.proxies.Count}; split the scene again");
            }
            catch
            {
                if (_world != 0) System.Api.world_destroy(System.Context, Handle);
                _world = 0;
                StreamSystem.ReleaseLayout(_layoutId);
                throw;
            }
            _cellState = new int[layout.cells.Count];
            _loaderState = new CellLoaderState();
            _queue = new List<QueuedCommand>();
            _requestedLayers = new int[layout.layers.Count];
            for (int i = 0; i < _requestedLayers.Length; i++) _requestedLayers[i] = -1;
            _time = 0;
            _ticks = 0;
            _blocking = false;
            Bind();
            Register();
        }

        // After a script reload: the library, the world and the loaded scenes are all still there.
        void Attach()
        {
            if (layout == null) { _world = 0; return; }
            StreamSystem.Open();
            var info = new AgesStreamWorldInfo { size = (uint)sizeof(AgesStreamWorldInfo), version = 1 };
            if (System.Api.world_get_info(System.Context, Handle, &info) < 0)
            {
                _world = 0;
                return;
            }
            _layoutId = info.layout_asset_id;
            StreamSystem.Keep(_layoutId, layout.cookedLayout);
            Bind();
            Register();
            Resync();
        }

        void Bind()
        {
            _proxies = new ProxyRegistry(layout.proxies, cell => _loader.Root(cell));
            _loader = _customLoader ?? CreateLoader();
            _executor = new CommandExecutor(layout.cells, _loader, _proxies, _queue);
            _cellByKey = new Dictionary<ulong, int>(layout.cells.Count);
            for (int i = 0; i < layout.cells.Count; i++) _cellByKey[layout.cells[i].key] = i;
            _maxCommands = Info.max_commands;
        }

        ICellLoader CreateLoader()
        {
            if (loaderMode == CellLoaderMode.Addressables)
            {
#if AGES_STREAM_ADDRESSABLES
                return new AddressablesCellLoader(layout.cells, _loaderState);
#else
                Debug.LogWarning("[ages stream] Addressables is not installed; loading cells as scenes", this);
#endif
            }
            return new SceneCellLoader(layout.cells, _loaderState);
        }

        void Register()
        {
            if (!s_Live.Contains(this)) s_Live.Add(this);
            if (Application.isPlaying) StreamingLoop.Install();
        }

        /// <summary>Unloads the cells and destroys the native world.</summary>
        public void Shutdown()
        {
            s_Live.Remove(this);
            if (!IsCreated) { ReleaseScratch(); return; }
            RestorePriority();
            // When the scene or the application is going away, so is the content.
            if (!s_Quitting && gameObject.scene.isLoaded) _loader?.UnloadAll();
            if (System.IsAttached)
            {
                System.Complete();
                System.Api.world_destroy(System.Context, Handle);
                StreamSystem.ReleaseLayout(_layoutId);
                AgesHost.DrainLog();
            }
            _world = 0;
            _loader = null;
            _executor = null;
            _proxies = null;
            _blocking = false;
            _areas.Clear();
            ReleaseScratch();
        }

        void ReleaseScratch()
        {
            if (_sources.IsCreated) _sources.Dispose();
            if (_shapes.IsCreated) _shapes.Dispose();
            if (_commands.IsCreated) _commands.Dispose();
            if (_reportArray.IsCreated) _reportArray.Dispose();
            if (_jobError.IsCreated) _jobError.Dispose();
        }

        // ---- config and info -----------------------------------------------------

        AgesStreamConfig BuildConfig()
        {
            var c = StreamingNative.DefaultConfig();
            config.Apply(ref c);
            return c;
        }

        /// <summary>Pushes <see cref="config"/> to the running world.</summary>
        public void ApplyConfig()
        {
            _configDirty = false;
            if (!IsCreated) return;
            var c = BuildConfig();
            AgesCore.Check(System.Api.world_set_config(System.Context, Handle, &c), "world_set_config");
        }

        public AgesStreamWorldInfo Info
        {
            get
            {
                var info = new AgesStreamWorldInfo { size = (uint)sizeof(AgesStreamWorldInfo), version = 1 };
                if (IsCreated) AgesCore.Check(System.Api.world_get_info(System.Context, Handle, &info), "world_get_info");
                return info;
            }
        }

        // ---- the frame -------------------------------------------------------------

        /// <summary>One streaming frame. Called by the player loop when <see cref="autoUpdate"/> is on.</summary>
        public void Tick(float deltaTime)
        {
            if (!IsCreated || _loader == null) return;
            System.Complete();
            if (_configDirty) ApplyConfig();
            _time += deltaTime;
            _ticks++;
            _activated.Clear();
            _unloaded.Clear();

            _reports.Clear();
            _loader.Poll(_reports);
            Report(_reports);

            GatherSources();
            var frame = new AgesStreamFrame
            {
                size = (uint)sizeof(AgesStreamFrame),
                version = 1,
                time = _time,
                delta = deltaTime,
                flags = (_blocking && waitOnBlocking ? AgesStreamH.AGES_STREAM_FRAME_BLOCKING : 0) |
                        (lowPerformance ? AgesStreamH.AGES_STREAM_FRAME_LOW_PERF : 0),
            };
            Upload(ref _sources, _sourceList);
            Upload(ref _shapes, _shapeList);
            var sources = new AgesCview { data = _sources.GetUnsafePtr(), count = (ulong)_sourceList.Count, stride = (uint)sizeof(AgesStreamSource) };
            var shapes = new AgesCview { data = _shapes.GetUnsafePtr(), count = (ulong)_shapeList.Count, stride = (uint)sizeof(AgesStreamShape) };
            uint jobs;
            AgesCore.Check(System.Api.update_begin(System.Context, Handle, &frame, sources, shapes, &jobs), "update_begin");

            int rangeError = 0;
            if (jobs > 0)
            {
                if (!_jobError.IsCreated) _jobError = new NativeArray<int>(1, Allocator.Persistent);
                _jobError[0] = 0;
                var job = new StreamRangeJob { World = Handle, Count = (int)jobs, Error = _jobError };
                job.Schedule(((int)jobs + StreamRangeJob.BatchSize - 1) / StreamRangeJob.BatchSize, 1).Complete();
                rangeError = _jobError[0];
            }

            // update_end must follow update_begin even if a job failed.
            AgesCore.Reserve(ref _commands, (int)_maxCommands);
            var view = new AgesView { data = _commands.GetUnsafePtr(), count = (ulong)_commands.Length, stride = (uint)sizeof(AgesStreamCommand) };
            var result = new AgesStreamFrameResult { size = (uint)sizeof(AgesStreamFrameResult), version = 1 };
            AgesCore.Check(System.Api.update_end(System.Context, Handle, view, &result), "update_end");
            AgesCore.Check(rangeError, "update_range");
            LastResult = result;

            int count = (int)result.command_count;
            _lastCommands.Clear();
            for (int i = 0; i < count; i++) _lastCommands.Add(_commands[i]);
            CommandsIssued?.Invoke(_lastCommands);

            UpdateBlocking((result.flags & AgesStreamH.AGES_STREAM_RESULT_BLOCK) != 0);
            // While blocking, activations already waiting for budget go at once too.
            _executor.budgetMilliseconds = _blocking && waitOnBlocking ? float.PositiveInfinity : executionBudgetMs;
            _executor.Execute(_commands, count);
            AgesHost.DrainLog();
            foreach (int cell in _unloaded) CellUnloaded?.Invoke(cell, layout.cells[cell]);
            foreach (int cell in _activated) CellActivated?.Invoke(cell, layout.cells[cell]);
        }

        static void Upload<T>(ref NativeArray<T> array, List<T> from) where T : unmanaged
        {
            AgesCore.Reserve(ref array, from.Count);
            for (int i = 0; i < from.Count; i++) array[i] = from[i];
        }

        void Report(List<AgesStreamCellReport> reports)
        {
            if (reports.Count == 0) return;
            Upload(ref _reportArray, reports);
            var view = new AgesCview { data = _reportArray.GetUnsafePtr(), count = (ulong)reports.Count, stride = (uint)sizeof(AgesStreamCellReport) };
            AgesCore.Check(System.Api.cells_report(System.Context, Handle, view), "cells_report");
            foreach (var r in reports)
            {
                int cell = (int)r.cell;
                int state = r.state == AgesStreamH.AGES_STREAM_FAILED ? AgesStreamH.AGES_STREAM_UNLOADED : r.state;
                int previous = _cellState[cell];
                _cellState[cell] = state;
                if (state == previous) continue;
                if (previous == AgesStreamH.AGES_STREAM_ACTIVATED) _proxies.HideCell(cell);
                if (state == AgesStreamH.AGES_STREAM_ACTIVATED) _activated.Add(cell);
                else if (state == AgesStreamH.AGES_STREAM_UNLOADED) _unloaded.Add(cell);
            }
        }

        /// <summary>
        /// Re-reports every cell that is not unloaded: what the library is told after
        /// a hot-swap or a script reload.
        /// </summary>
        public void Resync()
        {
            if (!IsCreated || _cellState == null) return;
            System.Complete();
            _reports.Clear();
            for (int i = 0; i < _cellState.Length; i++)
                if (_cellState[i] != AgesStreamH.AGES_STREAM_UNLOADED)
                    _reports.Add(new AgesStreamCellReport { cell = (uint)i, state = _cellState[i] });
            Report(_reports);
            LastResyncCount = _reports.Count;
            _reports.Clear();
            AgesHost.DrainLog();
            Resynced?.Invoke(LastResyncCount);
        }

        internal static void ResyncAll()
        {
            for (int i = 0; i < s_Live.Count; i++) s_Live[i].Resync();
        }

        void UpdateBlocking(bool block)
        {
            if (block == _blocking) return;
            _blocking = block;
            if (block && waitOnBlocking)
            {
                _savedPriority = (int)Application.backgroundLoadingPriority;
                Application.backgroundLoadingPriority = ThreadPriority.High;
                if (_loader is CellLoaderBase loader) loader.LoadPriority = 100;
            }
            else RestorePriority();
            OnBlockingChanged?.Invoke(block);
        }

        void RestorePriority()
        {
            if (_savedPriority < 0) return;
            Application.backgroundLoadingPriority = (ThreadPriority)_savedPriority;
            _savedPriority = -1;
            if (_loader is CellLoaderBase loader) loader.LoadPriority = 0;
        }

        // ---- sources ---------------------------------------------------------------

        void GatherSources()
        {
            _sourceList.Clear();
            _shapeList.Clear();
            var all = StreamingSource.All;
            for (int i = 0; i < all.Count; i++)
                if (all[i] != null) Gather(all[i]);
            foreach (var area in _areas) Gather(area);
            var camera = all.Count == 0 && cameraFallback ? Camera.main : null;
            if (camera != null)
                AddSource(EntityId.ToULong(camera.GetEntityId()), camera.transform.position, camera.transform.rotation,
                          AgesStreamH.AGES_STREAM_ACTIVATED, (int)StreamSourcePriority.Normal, 0, 0, 0f, 0);
        }

        void AddSource(ulong id, Vector3 position, Quaternion rotation, int target, int priority, uint flags, ulong mask,
                       float extraRadius, int shapeCount)
        {
            if (_sourceList.Count >= MaxSources)
            {
                Debug.LogWarning($"[ages stream] more than {MaxSources} streaming sources; the rest are ignored", this);
                _shapeList.RemoveRange(_shapeList.Count - shapeCount, shapeCount);
                return;
            }
            _sourceList.Add(new AgesStreamSource
            {
                id = id,
                position = Vec(position),
                rotation = Quat(rotation),
                target_state = target,
                priority = priority,
                flags = flags,
                grid_mask = mask,
                shape_first = (uint)(_shapeList.Count - shapeCount),
                shape_count = (uint)shapeCount,
                extra_radius = extraRadius,
            });
        }

        ulong GridBits(List<string> names)
        {
            ulong bits = 0;
            for (int g = 0; g < layout.grids.Count && g < 64; g++)
                if (names.Contains(layout.grids[g].name)) bits |= 1UL << g;
            return bits;
        }

        void Gather(StreamingSource s)
        {
            uint flags = (s.blockOnSlow ? AgesStreamH.AGES_STREAM_SRC_BLOCK_ON_SLOW : 0) |
                         (s.velocitySorting ? AgesStreamH.AGES_STREAM_SRC_VELOCITY_SORT : 0) |
                         (s.ignoreHeight ? AgesStreamH.AGES_STREAM_SRC_FORCE_2D : 0);
            ulong mask = 0;
            if (s.includeGrids.Count > 0)
            {
                mask = GridBits(s.includeGrids) & ~GridBits(s.excludeGrids);
                if (mask == 0) return; // names no grid of this layout (0 would mean all of them)
            }
            else if (s.excludeGrids.Count > 0)
            {
                mask = GridBits(s.excludeGrids);
                if (mask != 0) flags |= AgesStreamH.AGES_STREAM_SRC_EXCLUDE_GRIDS;
            }
            int shapes = 0;
            foreach (var shape in s.shapes)
            {
                if (_shapeList.Count >= MaxShapes) break;
                _shapeList.Add(new AgesStreamShape
                {
                    local_offset = Vec(shape.offset),
                    local_rotation = Quat(Quaternion.Euler(shape.rotation)),
                    radius = shape.radius,
                    range_scale = shape.rangeScale,
                    sector_angle = shape.sector ? shape.sectorAngle * Mathf.Deg2Rad : 2f * Mathf.PI,
                    flags = (shape.useGridRange ? AgesStreamH.AGES_STREAM_SHAPE_GRID_RANGE : 0) |
                            (shape.sector && shape.sectorAngle < 360f ? AgesStreamH.AGES_STREAM_SHAPE_SECTOR : 0),
                });
                shapes++;
            }
            AddSource(s.Id, s.transform.position, s.transform.rotation, (int)s.targetState, (int)s.priority, flags, mask,
                      s.extraRadius, shapes);
        }

        void Gather(StreamingArea area)
        {
            _shapeList.Add(new AgesStreamShape
            {
                local_rotation = Quat(Quaternion.identity),
                radius = area.Radius,
                range_scale = 1f,
                sector_angle = 2f * Mathf.PI,
            });
            AddSource(area.Id, area.Position, Quaternion.identity, AgesStreamH.AGES_STREAM_ACTIVATED,
                      (int)StreamSourcePriority.Highest, AgesStreamH.AGES_STREAM_SRC_BLOCK_ON_SLOW, 0, 0f, 1);
        }

        static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        static AgesQuat Quat(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };

        // ---- layers ------------------------------------------------------------------

        /// <summary>The layer's index in the layout, by asset or else by name. -1 if absent.</summary>
        public int LayerIndex(StreamLayer layer)
        {
            if (layout == null || layer == null) return -1;
            int i = layout.layers.IndexOf(layer);
            return i >= 0 ? i : layout.layers.FindIndex(l => l != null && l.NameId == layer.NameId);
        }

        int RequireLayer(StreamLayer layer)
        {
            int i = LayerIndex(layer);
            if (i < 0) throw new ArgumentException($"layer '{(layer != null ? layer.layerName : "null")}' is not in the layout");
            return i;
        }

        /// <summary>Takes effect at the next tick.</summary>
        public void SetLayerState(StreamLayer layer, StreamLayerState state) => SetLayerState(RequireLayer(layer), state);

        public void SetLayerState(int layer, StreamLayerState state)
        {
            if (!IsCreated) throw new InvalidOperationException("the streaming world has not been created");
            System.Complete();
            var value = new AgesStreamLayerState { layer = (uint)layer, state = (int)state };
            var view = new AgesCview { data = &value, count = 1, stride = (uint)sizeof(AgesStreamLayerState) };
            AgesCore.Check(System.Api.layers_set_state(System.Context, Handle, view), "layers_set_state");
            _requestedLayers[layer] = (int)state;
        }

        /// <summary>The state last asked for, before parents cap it.</summary>
        public StreamLayerState GetRequestedLayerState(int layer) =>
            _requestedLayers != null && _requestedLayers[layer] >= 0
                ? (StreamLayerState)_requestedLayers[layer]
                : layout.layers[layer].initialState;

        /// <summary>The effective state (capped by parents) as of the last tick.</summary>
        public StreamLayerState GetLayerState(StreamLayer layer) => GetLayerState(RequireLayer(layer));

        public StreamLayerState GetLayerState(int layer)
        {
            if (!IsCreated) throw new InvalidOperationException("the streaming world has not been created");
            int state;
            var view = new AgesView { data = &state, count = 1, stride = sizeof(int) };
            AgesCore.Check(System.Api.layers_get_state(System.Context, Handle, (uint)layer, view), "layers_get_state");
            return (StreamLayerState)state;
        }

        // ---- cells -------------------------------------------------------------------

        public int FindCell(ulong key) => _cellByKey != null && _cellByKey.TryGetValue(key, out var i) ? i : -1;

        /// <summary>The engine's view of a cell's content.</summary>
        public StreamLayerState GetCellState(int cell) => (StreamLayerState)_cellState[cell];

        public bool IsCellLoaded(ulong key)
        {
            int cell = FindCell(key);
            return cell >= 0 && _cellState[cell] != AgesStreamH.AGES_STREAM_UNLOADED;
        }

        public GameObject CellRoot(int cell) => _loader?.Root(cell);

        /// <summary>The library's per-cell runtime info, from cell `first` on.</summary>
        public void ReadCells(NativeArray<AgesStreamCellRuntime> into, int first = 0)
        {
            if (!IsCreated || into.Length == 0) return;
            var view = new AgesView { data = into.GetUnsafePtr(), count = (ulong)into.Length, stride = (uint)sizeof(AgesStreamCellRuntime) };
            AgesCore.Check(System.Api.cells_read(System.Context, Handle, (uint)first, view), "cells_read");
        }
    }
}
