// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Pcg
{
    /// <summary>Totals of the work one or more waves did.</summary>
    public struct GenerationStats
    {
        public int waves;
        public int tasksRun, tasksCached, tasksCulled;
        public int cellsCompleted, cellsCleaned;
        public long points;
        public double milliseconds;
    }

    /// <summary>
    /// One per scene (created on demand). Owns the native world: sends sources and
    /// generators, runs generation waves on the job system within a time budget,
    /// answers raycasts and applies spawn batches to the scene.
    /// </summary>
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Procedural Graph/World")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralWorld.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class ProceduralWorld : MonoBehaviour
    {
        [Header("Time budget per frame")]
        [AgesUnit("ms"), Min(0.1f)] public float playBudgetMs = 2;
        [AgesUnit("ms"), Min(0.1f)] public float editBudgetMs = 8;
        [Min(1)] public int prefabsPerFrame = 200;
        [Tooltip("Cells started per wave; 0 = no limit.")]
        [Min(0)] public int maxNewCellsPerWave;
        [Tooltip("1 generates on the main thread; 0 uses every job thread.")]
        [Min(0)] public int workerLimit;

        [Header("World")]
        [Tooltip("Added to Unity positions to get generation positions (floating origin).")]
        public Vector3 origin;
        [AgesUnit("MB"), Min(16)] public int cacheBudgetMB = 256;
        [Tooltip("Regenerate all output after the native library is reloaded.")]
        public bool regenerateAfterHotSwap = true;
        [Tooltip("In Edit Mode the scene view camera drives runtime generators too.")]
        public bool sceneViewGeneration = true;
        [Tooltip("Show the spawned objects in the Hierarchy instead of hiding them.")]
        public bool showSpawnedObjects;
        [Tooltip("Draw with Graphics.RenderMeshInstanced instead of a BatchRendererGroup.")]
        public bool forceInstancedFallback;

        [NonSerialized] bool _autoCreated;

        sealed class GeneratorState
        {
            public AgesPcgGenerator handle;
            public ulong hash;
            public ProceduralGraphAsset graph;
        }

        sealed class PendingQueries
        {
            public NativeArray<ulong> ids;
            public NativeArray<RaycastCommand> commands;
            public NativeArray<RaycastHit> hits;
            public JobHandle job;
        }

        AgesPcgWorld _world;
        bool _created, _failed, _ticking;
        InstanceRenderer _instances;
        PrefabSpawner _prefabs;
        readonly Dictionary<ProceduralSource, (ulong id, ulong revision)> _sources =
            new Dictionary<ProceduralSource, (ulong, ulong)>();
        readonly Dictionary<ProceduralGenerator, GeneratorState> _generators =
            new Dictionary<ProceduralGenerator, GeneratorState>();
        // Kept after a generator is removed: its batch events still name it.
        readonly Dictionary<ulong, GeneratorState> _byHandle = new Dictionary<ulong, GeneratorState>();
        readonly HashSet<ulong> _batches = new HashSet<ulong>();
        PendingQueries _queries;

        /// <summary>The native world (for tools).</summary>
        public AgesPcgWorld Handle => _world;
        public bool IsCreated => _created;
        public InstanceRenderer Instances => _instances;
        public PrefabSpawner Prefabs => _prefabs;
        /// <summary>Ids of the spawn batches currently in the scene.</summary>
        public IReadOnlyCollection<ulong> BatchIds => _batches;
        /// <summary>Totals since the world was created.</summary>
        [System.NonSerialized] public GenerationStats Stats;
        /// <summary>Every event the library reports, after the world has applied it.</summary>
        public event Action<AgesPcgEvent> EventReceived;

        public static ProceduralWorld For(Scene scene)
        {
            foreach (var w in ProceduralRegistry.Worlds)
                if (w != null && w.gameObject.scene == scene) return w;
            return null;
        }

        /// <summary>The scene's world, created (and not saved) if the scene has none.</summary>
        public static ProceduralWorld Require(Scene scene)
        {
            var world = For(scene);
            if (world != null) return world;
            foreach (var w in FindObjectsByType<ProceduralWorld>(FindObjectsInactive.Exclude))
                if (w.gameObject.scene == scene) return w;
            if (!scene.IsValid() || !scene.isLoaded && Application.isPlaying) return null;
            var go = new GameObject("Procedural World") { hideFlags = HideFlags.DontSave };
            if (scene.isLoaded && go.scene != scene) SceneManager.MoveGameObjectToScene(go, scene);
            go.SetActive(false);
            world = go.AddComponent<ProceduralWorld>();
            world._autoCreated = true;
            go.SetActive(true);
            return world;
        }

        void OnEnable()
        {
            // A saved world wins over one created before it was loaded.
            var other = For(gameObject.scene);
            if (other != null && other != this)
            {
                if (_autoCreated || !other._autoCreated) { enabled = false; return; }
                other.enabled = false;
                if (Application.isPlaying) Destroy(other.gameObject);
                else DestroyImmediate(other.gameObject);
            }
            ProceduralRegistry.Worlds.Add(this);
            _failed = false;
            PcgSystem.Swapped += OnSwapped;
#if UNITY_EDITOR
            UnityEditor.EditorApplication.update += EditorTick;
#endif
        }

        void OnDisable()
        {
#if UNITY_EDITOR
            UnityEditor.EditorApplication.update -= EditorTick; // also when this world never registered
#endif
            if (!ProceduralRegistry.Worlds.Remove(this)) return;
            PcgSystem.Swapped -= OnSwapped;
            Destroy();
        }

        void LateUpdate()
        {
            if (Application.isPlaying) Tick(playBudgetMs);
        }

#if UNITY_EDITOR
        void EditorTick()
        {
            if (this == null) { UnityEditor.EditorApplication.update -= EditorTick; return; } // destroyed with its scene
            if (!Application.isPlaying && !UnityEditor.EditorApplication.isCompiling && !Application.isBatchMode)
                Tick(editBudgetMs);
        }
#endif

        // ---- lifetime ----------------------------------------------------------------

        bool Ensure()
        {
            if (_created) return true;
            if (_failed) return false;
            try
            {
                PcgSystem.Open();
                PcgSystem.Handle.Closed -= OnClosed;
                PcgSystem.Handle.Closed += OnClosed;
                var desc = new AgesPcgWorldDesc
                {
                    size = (uint)sizeof(AgesPcgWorldDesc),
                    version = AgesPcgH.AGES_PCG_WORLD_DESC_VERSION,
                    cache_budget_bytes = (ulong)cacheBudgetMB << 20,
                    flags = Application.isEditor ? AgesPcgH.AGES_PCG_WORLD_KEEP_INSPECTION : 0,
                };
                AgesPcgWorld world;
                AgesCore.Check(Api.world_create(Ctx, &desc, &world), "world_create");
                _world = world;
                _created = true;
                Stats = default;
                _instances = new InstanceRenderer(forceInstancedFallback);
                _prefabs = new PrefabSpawner(gameObject.scene) { ShowInHierarchy = showSpawnedObjects };
                return true;
            }
            catch (Exception e)
            {
                _failed = true; // log once, not every frame
                Debug.LogException(e, this);
                return false;
            }
        }

        static ref AgesPcgApi Api => ref PcgSystem.Handle.Api;
        static void* Ctx => PcgSystem.Handle.Context;

        void Destroy()
        {
            DropQueries();
            if (_created && PcgSystem.Handle.IsAttached) Api.world_destroy(Ctx, _world);
            Forget();
        }

        void OnClosed() => Forget();

        void Forget()
        {
            _created = false;
            _world = default;
            _instances?.Dispose();
            _prefabs?.Dispose();
            _instances = null;
            _prefabs = null;
            _sources.Clear();
            _generators.Clear();
            _byHandle.Clear();
            _batches.Clear();
        }

        /// <summary>Destroys the native world and all output; the next tick builds it again.</summary>
        public void ResetWorld()
        {
            Destroy();
            _failed = false;
        }

        // The swap moved worlds and generators across; source data and the result
        // cache are not part of the state.
        void OnSwapped()
        {
            if (!_created) return;
            DropQueries(); // the new image forgot their ids
            var context = Context();
            foreach (var pair in _sources)
            {
                if (pair.Key == null) continue;
                context.Source = pair.Key;
                pair.Key.Push(context); // same revision: restores data without dirtying cells
            }
            if (!regenerateAfterHotSwap) return;
            foreach (var g in _generators.Values)
                Api.generator_request(Ctx, g.handle, AgesPcgH.AGES_PCG_REQUEST_REFRESH, null);
        }

        // ---- the frame ----------------------------------------------------------------

        /// <summary>One frame of work: sync, generate for up to `budgetMs`, apply the results.</summary>
        public void Tick(float budgetMs)
        {
            if (_ticking || !Ensure()) return;
            _ticking = true;
            try
            {
                Sync();
                SyncGenerationSources();
                CompleteQueries();
                RunWaves(budgetMs);
                IssueQueries();
                bool changed = DrainEvents();
                _prefabs.ShowInHierarchy = showSpawnedObjects;
                changed |= _prefabs.HasPending;
                _prefabs.Tick(prefabsPerFrame);
                _instances.DrawFallback();
#if UNITY_EDITOR
                if (changed && !Application.isPlaying) UnityEditor.SceneView.RepaintAll();
#endif
            }
            finally { _ticking = false; }
        }

        /// <summary>
        /// Generates until nothing is left to do (or the time limit passes), answering
        /// raycasts at once and placing every prefab. For tools, tests and loading screens.
        /// Returns false on timeout.
        /// </summary>
        public bool GenerateNow(float timeoutSeconds = 60)
        {
            if (!Ensure()) return false;
            var clock = System.Diagnostics.Stopwatch.StartNew();
            Sync();
            SyncGenerationSources();
            while (true)
            {
                CompleteQueries();
                int status = RunWaves(10);
                IssueQueries();
                CompleteQueries();
                DrainEvents();
                _prefabs.Tick(int.MaxValue);
                if (status == AgesPcgH.AGES_PCG_STATUS_IDLE) return true;
                if (clock.Elapsed.TotalSeconds > timeoutSeconds) return false;
            }
        }

        AgesPcgDvec3 Native(Vector3 p) => new AgesPcgDvec3
        {
            x = (double)p.x + origin.x, y = (double)p.y + origin.y, z = (double)p.z + origin.z,
        };

        ProceduralSource.PushContext Context() => new ProceduralSource.PushContext { World = _world, Origin = origin };

        /// <summary>Sends changed sources and generators to the library.</summary>
        public void Sync()
        {
            if (!Ensure()) return;
            bool sourcesChanged = SyncSources();
            SyncGenerators(sourcesChanged);
        }

        bool Mine(Component c) => c != null && c.gameObject.scene == gameObject.scene;

        bool SyncSources()
        {
            bool changed = false;
            var seen = new HashSet<ProceduralSource>();
            var ids = new HashSet<ulong>();
            PushList.Clear();
            foreach (var s in ProceduralRegistry.Sources)
                if (Mine(s)) PushList.Add(s);
            PushList.Sort((a, b) => a.SourceId.CompareTo(b.SourceId));
            var context = Context();
            // Removals first, so a replaced source never collides with its successor.
            foreach (var s in PushList) seen.Add(s);
            Stale.Clear();
            foreach (var pair in _sources)
                if (!seen.Contains(pair.Key)) Stale.Add(pair.Key);
            foreach (var s in Stale)
            {
                Api.source_remove(Ctx, _world, _sources[s].id);
                _sources.Remove(s);
                changed = true;
            }
            foreach (var s in PushList)
            {
                while (!ids.Add(s.SourceId)) s.ReassignSourceId(); // a duplicated object
                s.Poll();
                bool known = _sources.TryGetValue(s, out var sent);
                if (known && sent.id == s.SourceId && sent.revision == s.Revision) continue;
                if (known && sent.id != s.SourceId) Api.source_remove(Ctx, _world, sent.id);
                context.Source = s;
                s.Push(context);
                _sources[s] = (s.SourceId, s.Revision);
                changed = true;
            }
            return changed;
        }

        static readonly List<ProceduralSource> PushList = new List<ProceduralSource>();
        static readonly List<ProceduralSource> Stale = new List<ProceduralSource>();

        void SyncGenerators(bool sourcesChanged)
        {
            var list = new List<ProceduralGenerator>();
            foreach (var g in ProceduralRegistry.Generators)
                if (Mine(g) && g.graph != null && g.graph.blob != null && g.graph.blob.Length > 0) list.Add(g);
            list.Sort((a, b) => a.Id.CompareTo(b.Id));

            List<ProceduralGenerator> gone = null;
            foreach (var pair in _generators)
                if (!list.Contains(pair.Key)) (gone ??= new List<ProceduralGenerator>()).Add(pair.Key);
            if (gone != null)
                foreach (var g in gone)
                {
                    Api.generator_destroy(Ctx, _generators[g].handle); // BATCH_REMOVED events follow
                    _generators.Remove(g);
                }

            var ids = new HashSet<ulong>();
            foreach (var g in list)
            {
                while (!ids.Add(g.Id)) g.ReassignId();
                try { Sync(g, sourcesChanged); }
                catch (Exception e)
                {
                    Debug.LogException(e, g);
                    g.enabled = false; // a broken graph asset must not log every frame
                }
            }
        }

        void Sync(ProceduralGenerator g, bool sourcesChanged)
        {
            g.graph.Register();
            var desc = new AgesPcgGeneratorDesc
            {
                size = (uint)sizeof(AgesPcgGeneratorDesc),
                version = AgesPcgH.AGES_PCG_GENERATOR_DESC_VERSION,
                graph_asset_id = g.graph.assetId,
                user = g.Id,
                half_extents = new AgesPcgDvec3 { x = Mathf.Abs(g.size.x) * 0.5, y = Mathf.Abs(g.size.y) * 0.5, z = Mathf.Abs(g.size.z) * 0.5 },
                seed = g.seed,
                default_grid_m = (uint)Mathf.Max(0, g.gridSize),
                generation_radius_scale = g.generationRadiusScale,
                cleanup_radius_scale = g.cleanupRadiusScale,
            };
            var t = g.transform;
            Quaternion r = t.rotation;
            Vector3 s = t.lossyScale;
            desc.transform = new AgesPcgDtransform
            {
                rot = new AgesPcgDquat { x = r.x, y = r.y, z = r.z, w = r.w },
                pos = Native(t.position),
                scale = new AgesPcgDvec3 { x = s.x, y = s.y, z = s.z },
            };
            desc.flags = (g.partitioned ? AgesPcgH.AGES_PCG_GEN_PARTITIONED : 0) |
                         (g.runtimeGeneration ? AgesPcgH.AGES_PCG_GEN_RUNTIME : 0) |
                         (g.generateOnLoad ? AgesPcgH.AGES_PCG_GEN_ON_CREATE : 0) |
                         (g.grid3D ? AgesPcgH.AGES_PCG_GEN_GRID_3D : 0);

            int count = 0;
            foreach (var o in g.overrides)
                if (o.enabled && !string.IsNullOrEmpty(o.name)) count++;
            var columns = new NativeArray<AgesPcgAttrColumn>(count, Allocator.Temp);
            var values = new NativeArray<AgesPcgDtransform>(count, Allocator.Temp); // the largest value type
            var texts = new List<NativeArray<byte>>();
            ulong hash = 1469598103934665603UL;
            void Hash(void* data, int size)
            {
                var p = (byte*)data;
                for (int b = 0; b < size; b++) hash = unchecked((hash ^ p[b]) * 1099511628211UL);
            }
            int at = 0;
            var slots = (AgesPcgDtransform*)values.GetUnsafePtr();
            foreach (var o in g.overrides)
            {
                if (!o.enabled || string.IsNullOrEmpty(o.name)) continue;
                void* slot = slots + at;
                uint stride = WriteValue(o, slot, texts);
                uint name = PcgSystem.RegisterName(o.name);
                columns[at] = new AgesPcgAttrColumn { name_id = name, type = o.type, data = new AgesCview { data = slot, count = 1, stride = stride } };
                Hash(&name, 4);
                int type = o.type;
                Hash(&type, 4);
                if (o.type != AgesPcgH.AGES_PCG_ATTR_STRING) Hash(slot, (int)stride);
                else { uint text = AgesCore.NameId(o.text); Hash(&text, 4); }
                at++;
            }
            desc.param_count = (uint)count;
            desc.@params = count > 0 ? (AgesPcgAttrColumn*)columns.GetUnsafePtr() : null;

            var plain = desc;
            plain.@params = null;
            Hash(&plain, sizeof(AgesPcgGeneratorDesc));
            int blob = g.graph.blob.GetHashCode(); // a re-imported graph is a new array
            Hash(&blob, 4);

            if (!_generators.TryGetValue(g, out var state))
            {
                AgesPcgGenerator handle;
                AgesCore.Check(Api.generator_create(Ctx, _world, &desc, &handle), $"generator_create({g.name})");
                state = new GeneratorState { handle = handle, hash = hash, graph = g.graph };
                _generators.Add(g, state);
                _byHandle[handle.id] = state;
            }
            else
            {
                bool updated = state.hash != hash;
                if (updated)
                {
                    AgesCore.Check(Api.generator_update(Ctx, state.handle, &desc), $"generator_update({g.name})");
                    state.hash = hash;
                    state.graph = g.graph;
                }
                if (g.autoRefresh && (updated || sourcesChanged))
                    Api.generator_request(Ctx, state.handle, AgesPcgH.AGES_PCG_REQUEST_REFRESH, null);
            }
            columns.Dispose();
            values.Dispose();
            foreach (var text in texts) text.Dispose();
        }

        static uint WriteValue(ParameterOverride o, void* slot, List<NativeArray<byte>> texts)
        {
            var v = o.number;
            switch (o.type)
            {
                case AgesPcgH.AGES_PCG_ATTR_F32: *(float*)slot = v.x; return 4;
                case AgesPcgH.AGES_PCG_ATTR_F64: *(double*)slot = v.x; return 8;
                case AgesPcgH.AGES_PCG_ATTR_I32: *(int*)slot = Mathf.RoundToInt(v.x); return 4;
                case AgesPcgH.AGES_PCG_ATTR_I64: *(long*)slot = Mathf.RoundToInt(v.x); return 8;
                case AgesPcgH.AGES_PCG_ATTR_BOOL: *(uint*)slot = v.x != 0 ? 1u : 0u; return 4;
                case AgesPcgH.AGES_PCG_ATTR_NAME: *(uint*)slot = PcgSystem.RegisterName(o.text ?? ""); return 4;
                case AgesPcgH.AGES_PCG_ATTR_STRING:
                    var utf8 = new NativeArray<byte>(AgesCore.Utf8(o.text ?? ""), Allocator.Temp);
                    texts.Add(utf8);
                    *(void**)slot = utf8.GetUnsafePtr();
                    return (uint)sizeof(void*);
                case AgesPcgH.AGES_PCG_ATTR_VEC2:
                    ((double*)slot)[0] = v.x; ((double*)slot)[1] = v.y; return 16;
                case AgesPcgH.AGES_PCG_ATTR_VEC3:
                case AgesPcgH.AGES_PCG_ATTR_EULER:
                    ((double*)slot)[0] = v.x; ((double*)slot)[1] = v.y; ((double*)slot)[2] = v.z; return 24;
                default:
                    ((double*)slot)[0] = v.x; ((double*)slot)[1] = v.y; ((double*)slot)[2] = v.z; ((double*)slot)[3] = v.w; return 32;
            }
        }

        /// <summary>generator_request, creating or updating the generator first.</summary>
        public void Request(ProceduralGenerator g, int request)
        {
            if (!Ensure()) return;
            Sync();
            if (_generators.TryGetValue(g, out var state))
                AgesCore.Check(Api.generator_request(Ctx, state.handle, request, null), "generator_request");
        }

        public bool TryGetNative(ProceduralGenerator g, out AgesPcgGenerator handle)
        {
            bool found = _generators.TryGetValue(g, out var state);
            handle = found ? state.handle : default;
            return found;
        }

        public bool TryGetInfo(ProceduralGenerator g, out AgesPcgGeneratorInfo info)
        {
            var i = new AgesPcgGeneratorInfo { size = (uint)sizeof(AgesPcgGeneratorInfo), version = AgesPcgH.AGES_PCG_GENERATOR_INFO_VERSION };
            bool ok = _created && _generators.TryGetValue(g, out var state) && Api.generator_info(Ctx, state.handle, &i) >= 0;
            info = i;
            return ok;
        }

        public bool TryGetBatchInfo(ulong batchId, out AgesPcgBatchInfo info)
        {
            var i = new AgesPcgBatchInfo { size = (uint)sizeof(AgesPcgBatchInfo), version = AgesPcgH.AGES_PCG_BATCH_INFO_VERSION };
            bool ok = _created && Api.batch_info(Ctx, _world, batchId, &i) >= 0;
            info = i;
            return ok;
        }

        void SyncGenerationSources()
        {
            var list = new NativeList<AgesPcgGenSource>(4, Allocator.Temp);
            void Add(ulong id, Transform t, bool direction, float radiusScale)
            {
                var f = t.forward;
                list.Add(new AgesPcgGenSource
                {
                    id = id,
                    position = Native(t.position),
                    direction = new AgesVec3 { x = f.x, y = f.y, z = f.z },
                    radius_scale = radiusScale,
                    flags = direction ? AgesPcgH.AGES_PCG_GENSRC_HAS_DIRECTION : 0,
                });
            }
            ulong n = 1;
            foreach (var s in ProceduralRegistry.GenerationSources)
                if (Mine(s)) Add(n++, s.transform, s.useDirection, s.radiusScale);
#if UNITY_EDITOR
            var view = UnityEditor.SceneView.lastActiveSceneView;
            if (sceneViewGeneration && !Application.isPlaying && view != null && view.camera != null)
                Add(n, view.camera.transform, true, 1);
#endif
            Api.gen_sources_set(Ctx, _world, (AgesPcgGenSource*)list.GetUnsafeReadOnlyPtr(), (uint)list.Length);
            list.Dispose();
        }

        // ---- waves --------------------------------------------------------------------

        [BurstCompile(CompileSynchronously = true)]
        struct WaveJob : IJobParallelFor
        {
            public AgesPcgWorld world;
            [NativeSetThreadIndex] public int thread;

            public void Execute(int index)
            {
                ref var slot = ref PcgShared.Slot.Data;
                slot.api.exec_run_range(slot.ctx, world, (uint)index, (uint)index + 1, (uint)thread);
            }
        }

        /// <summary>Runs waves until idle, blocked on queries or out of time; returns the last status.</summary>
        int RunWaves(float budgetMs)
        {
            var clock = System.Diagnostics.Stopwatch.StartNew();
            bool single = workerLimit == 1;
            var parameters = new AgesPcgExecParams
            {
                size = (uint)sizeof(AgesPcgExecParams),
                version = AgesPcgH.AGES_PCG_EXEC_PARAMS_VERSION,
                max_new_cells = (uint)maxNewCellsPerWave,
                worker_count = single ? 1u : (uint)JobsUtility.ThreadIndexCount,
            };
            var plan = new AgesPcgExecPlan { size = (uint)sizeof(AgesPcgExecPlan), version = AgesPcgH.AGES_PCG_EXEC_PLAN_VERSION };
            var stats = new AgesPcgExecStats { size = (uint)sizeof(AgesPcgExecStats), version = AgesPcgH.AGES_PCG_EXEC_STATS_VERSION };
            while (true)
            {
                int r = Api.exec_begin(Ctx, _world, &parameters, &plan);
                if (r < 0)
                {
                    Debug.LogError($"[ages] pcg exec_begin: {AgesCore.ResultName(r)}", this);
                    return AgesPcgH.AGES_PCG_STATUS_IDLE;
                }
                if (plan.status != AgesPcgH.AGES_PCG_STATUS_WORK) break;
                if (single) Api.exec_run_range(Ctx, _world, 0, plan.work_count, 0);
                else
                {
                    int batch = Mathf.Max(1, (int)plan.work_count / (JobsUtility.ThreadIndexCount * 4));
                    new WaveJob { world = _world }.Schedule((int)plan.work_count, batch).Complete();
                }
                r = Api.exec_end(Ctx, _world, &stats);
                if (r < 0)
                {
                    Debug.LogError($"[ages] pcg exec_end: {AgesCore.ResultName(r)}", this);
                    return AgesPcgH.AGES_PCG_STATUS_IDLE;
                }
                Stats.waves++;
                Stats.tasksRun += (int)stats.tasks_run;
                Stats.tasksCached += (int)stats.tasks_cached;
                Stats.tasksCulled += (int)stats.tasks_culled;
                Stats.cellsCompleted += (int)stats.cells_completed;
                Stats.cellsCleaned += (int)stats.cells_cleaned;
                Stats.points += (long)stats.points_produced;
                if (clock.Elapsed.TotalMilliseconds >= budgetMs) break;
            }
            Stats.milliseconds += clock.Elapsed.TotalMilliseconds;
            AgesHost.DrainLog();
            return plan.status;
        }

        // ---- host queries ---------------------------------------------------------------

        void IssueQueries()
        {
            if (_queries != null) return;
            const int Capacity = 4096;
            var buffer = new NativeArray<AgesPcgQuery>(Capacity, Allocator.Temp);
            uint count = 0;
            Api.queries_fetch(Ctx, _world, (AgesPcgQuery*)buffer.GetUnsafePtr(), Capacity, &count);
            if (count == 0) return;

            var q = new PendingQueries
            {
                ids = new NativeArray<ulong>((int)count, Allocator.Persistent),
                commands = new NativeArray<RaycastCommand>((int)count, Allocator.Persistent),
                hits = new NativeArray<RaycastHit>((int)count, Allocator.Persistent),
            };
            for (int i = 0; i < count; i++)
            {
                var item = buffer[i];
                q.ids[i] = item.query_id;
                var from = new Vector3((float)(item.origin.x - origin.x), (float)(item.origin.y - origin.y), (float)(item.origin.z - origin.z));
                var direction = new Vector3(item.direction.x, item.direction.y, item.direction.z);
                bool backfaces = (item.flags & AgesPcgH.AGES_PCG_QUERY_IGNORE_BACKFACES) == 0;
                var parameters = new QueryParameters((int)item.layer_mask, false, QueryTriggerInteraction.Ignore, backfaces);
                q.commands[i] = new RaycastCommand(gameObject.scene.GetPhysicsScene(), from, direction, parameters,
                                                   (float)Math.Min(item.max_distance, 1e6));
            }
            Physics.SyncTransforms(); // colliders moved this frame, or Edit Mode
            q.job = RaycastCommand.ScheduleBatch(q.commands, q.hits, 32);
            _queries = q;
        }

        void CompleteQueries()
        {
            var q = _queries;
            if (q == null) return;
            q.job.Complete();
            int count = q.ids.Length;
            var results = new NativeArray<AgesPcgQueryResult>(count, Allocator.Temp);
            for (int i = 0; i < count; i++)
            {
                var hit = q.hits[i];
                var result = new AgesPcgQueryResult { query_id = q.ids[i] };
                var entity = hit.colliderEntityId;
                if (entity != EntityId.None)
                {
                    result.hit = 1;
                    result.position = Native(hit.point);
                    result.normal = new AgesVec3 { x = hit.normal.x, y = hit.normal.y, z = hit.normal.z };
                    result.distance = hit.distance;
                    result.hit_object = EntityId.ToULong(entity);
                }
                results[i] = result;
            }
            Api.queries_submit(Ctx, _world, (AgesPcgQueryResult*)results.GetUnsafeReadOnlyPtr(), (uint)count);
            Free(q);
            _queries = null;
        }

        void DropQueries()
        {
            if (_queries == null) return;
            _queries.job.Complete();
            Free(_queries);
            _queries = null;
        }

        static void Free(PendingQueries q)
        {
            q.ids.Dispose();
            q.commands.Dispose();
            q.hits.Dispose();
        }

        // ---- events and batches -------------------------------------------------------------

        bool DrainEvents()
        {
            const int Capacity = 256;
            var buffer = stackalloc AgesPcgEvent[Capacity];
            uint count;
            bool changed = false;
            do
            {
                count = 0;
                Api.events_drain(Ctx, _world, buffer, Capacity, &count);
                for (int i = 0; i < count; i++)
                {
                    var e = buffer[i];
                    switch (e.kind)
                    {
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_ADDED:
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_CHANGED:
                            Apply(e);
                            changed = true;
                            break;
                        case AgesPcgH.AGES_PCG_EVENT_BATCH_REMOVED:
                            _instances.Remove(e.batch_id);
                            _prefabs.Remove(e.batch_id);
                            _batches.Remove(e.batch_id);
                            changed = true;
                            break;
                        case AgesPcgH.AGES_PCG_EVENT_NODE_ERROR:
                            Debug.LogWarning($"[ages] pcg node {e.node_index} failed (code {e.code}) in cell {e.cell.x},{e.cell.y}", this);
                            break;
                    }
                    EventReceived?.Invoke(e);
                }
            } while (count == Capacity);
            return changed;
        }

        void Apply(in AgesPcgEvent e)
        {
            if (!TryGetBatchInfo(e.batch_id, out var info)) return; // removed again already
            if (info.kind == AgesPcgH.AGES_PCG_BATCH_DEBUG) return;  // drawn by editor tools
            if (!_byHandle.TryGetValue(info.generator.id, out var state) || state.graph == null) return;

            int n = (int)info.instance_count, floats = (int)info.custom_float_count;
            var transforms = new NativeArray<AgesTransform>(n, Allocator.TempJob);
            var custom = new NativeArray<float>(n * floats, Allocator.TempJob);
            var at = new AgesPcgDvec3 { x = origin.x, y = origin.y, z = origin.z };
            var customView = default(AgesView);
            if (floats > 0)
                customView = new AgesView { data = custom.GetUnsafePtr(), count = (ulong)n, stride = (uint)(floats * 4) };
            uint read = 0;
            int r = Api.batch_read(Ctx, _world, e.batch_id, 0, &at, AgesCore.View(transforms), customView, default, &read);
            if (r >= 0)
            {
                _batches.Add(e.batch_id);
                if (info.kind == AgesPcgH.AGES_PCG_BATCH_INSTANCES)
                {
                    var entry = state.graph.FindMesh(info.asset_id);
                    if (entry == null) Debug.LogWarning($"[ages] {state.graph.name}: no mesh entry {info.asset_id}", state.graph);
                    _instances.Set(e.batch_id, entry, transforms, custom, floats, gameObject.layer,
                                   (info.flags & AgesPcgH.AGES_PCG_BATCH_REVERSE_CULLING) != 0);
                }
                else
                {
                    var entry = state.graph.FindPrefab(info.asset_id);
                    if (entry == null) Debug.LogWarning($"[ages] {state.graph.name}: no prefab entry {info.asset_id}", state.graph);
                    _prefabs.Set(e.batch_id, info.generator.id, info.cell, entry?.prefab, transforms);
                }
            }
            transforms.Dispose();
            custom.Dispose();
        }
    }
}
