// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using UnityEngine;

namespace Ages.Destruct
{
    /// <summary>
    /// Many collections at once, on worker threads. The library's threading rules (ages_destruct.h) allow fracture, cluster,
    /// edit and cook on distinct builders at the same time (OBJECT), and render-mesh and asset reads beside them (READ), but
    /// never a MAIN call (builder create/destroy, asset register, a world step) while any of those run. So a batch goes:
    ///   1. main: each source read and its builder made (MAIN)
    ///   2. workers: recipe steps, render mesh read, cook (OBJECT, READ), one builder per worker at a time
    ///   3. main: cooked collections registered (MAIN)
    ///   4. workers: hulls read and cooked for the physics engine (READ; PhysCooker is thread-safe)
    ///   5. main: Unity meshes made, builders destroyed (MAIN), results applied
    /// While a batch is in steps 2 or 4, <see cref="Busy"/> is true and destruction worlds skip their step; make no other call
    /// into the destruct system then. The results are the same bytes as <see cref="Rebuild"/> one by one (same builder
    /// operations, each builder on one thread).
    /// With <see cref="CacheDirectory"/> set, a built collection is written there and later builds of the same source, recipe and
    /// settings read it back instead (a later cold start skips the fracture).
    /// </summary>
    public static unsafe partial class DestructCollectionBuild
    {
        /// <summary>True while worker threads are inside the destruct library (no MAIN calls then: worlds skip their step).</summary>
        public static bool Busy => Volatile.Read(ref s_Busy) != 0;
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] static int s_Busy;

        /// <summary>Folder for built collections (null: no cache). The key covers the merged source mesh, recipe, cook
        /// settings and the library's API and state versions; bump <see cref="CacheFormat"/> when the fracture output changes
        /// without an API version change.</summary>
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] public static string CacheDirectory;
        public const int CacheFormat = 1;

        /// <summary>Counts of the last batch (built, read from the cache) and its wall time per phase, for load reports.</summary>
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] public static (int built, int cached, float mainMs, float workMs) LastBatch;

        /// <summary>Builds every asset in place (like <see cref="Rebuild"/> on each), using up to <paramref name="threads"/>
        /// workers (0: one less than the cores). Blocks until done.</summary>
        public static void BuildMany(IList<DestructCollectionAsset> assets, int threads = 0)
        {
            var e = BuildManySteps(assets, threads);
            while (e.MoveNext()) if (e.Current is Task t) t.Wait();
        }

        /// <summary><see cref="BuildMany"/> for a coroutine: yields while the workers run, so frames keep coming (a loading screen
        /// stays animated). The current value is the running Task (null between phases).</summary>
        public static IEnumerator BuildManySteps(IList<DestructCollectionAsset> assets, int threads = 0)
        {
            if (assets == null || assets.Count == 0) yield break;
            int workers = threads > 0 ? threads : Mathf.Max(1, Environment.ProcessorCount - 1);
            // at most this many live builders per batch (the library holds AGES_DESTRUCT_MAX_BUILDERS; leave room for editors)
            const int Batch = 32;
            var sw = System.Diagnostics.Stopwatch.StartNew();
            double work = 0; int built = 0, cached = 0;
            for (int start = 0; start < assets.Count; start += Batch)
            {
                int n = Mathf.Min(Batch, assets.Count - start);
                var jobs = new Job[n];
                try
                {
                    // 1. main: sources read, cache looked up, builders made
                    DestructSystem.Open();
                    Ages.Physics.PhysSystem.Open();
                    for (int i = 0; i < n; i++)
                    {
                        var a = assets[start + i];
                        if (a == null) continue;
                        if (a.sourceMesh == null) throw new InvalidOperationException("Assign a source mesh first.");
                        var j = jobs[i] = new Job { asset = a, source = Gather(a) };
                        if (CacheDirectory != null)
                        {
                            j.key = CacheKey(j.source, a);
                            j.result = CacheRead(j.key, a);
                            if (j.result != null) { cached++; continue; }
                        }
                        j.builder = CreateBuilder(j.source);
                        j.hasBuilder = true;
                    }
                    // 2. workers: recipe, render read, cook
                    var t0 = sw.Elapsed.TotalMilliseconds;
                    var task = RunOnWorkers(jobs, workers, j => j.hasBuilder, j =>
                    {
                        uint warnings = 0;
                        foreach (var step in j.asset.recipe.steps) warnings |= ApplyStep(j.builder, step, j.source.interiorId);
                        j.warnings = warnings;
                        j.render = ReadRender(j.builder);
                        j.cooked = Cook(j.builder, j.asset.settings);
                        j.id = DestructSystem.Fnv64(j.cooked);
                    });
                    while (!task.IsCompleted) yield return task;
                    Rethrow(task, jobs);
                    // 3. main: registered
                    foreach (var j in jobs) if (j != null && j.hasBuilder) DestructSystem.EnsureAsset(j.id, j.cooked);
                    // 4. workers: hulls
                    task = RunOnWorkers(jobs, workers, j => j.hasBuilder, j => j.hulls = Hulls(j.id, out j.nodeCount, out j.partHulls));
                    while (!task.IsCompleted) yield return task;
                    Rethrow(task, jobs);
                    work += sw.Elapsed.TotalMilliseconds - t0;
                    // 5. main: meshes, results
                    foreach (var j in jobs)
                    {
                        if (j == null) continue;
                        if (j.result == null)
                        {
                            var mesh = MakeMesh(j.render, out var submeshMaterials);
                            mesh.name = j.asset.name + " Pieces";
                            j.result = new Result
                            {
                                cooked = j.cooked, renderMesh = mesh, hulls = j.hulls, partHulls = j.partHulls, nodeCount = j.nodeCount,
                                submeshMaterials = submeshMaterials, interiorMaterialId = j.source.interiorId, warnings = j.warnings,
                            };
                            built++;
                            if (CacheDirectory != null) CacheWrite(j.key, j.result, j.render);
                        }
                        Apply(j.asset, j.result);
                    }
                }
                finally
                {
                    foreach (var j in jobs)
                        if (j != null && j.hasBuilder) { j.hasBuilder = false; DestroyBuilder(j.builder); }
                }
                yield return null;
            }
            LastBatch = (built, cached, (float)(sw.Elapsed.TotalMilliseconds - work), (float)work);
        }

        // MAIN (kept out of the iterator: no unsafe code in iterators)
        static void DestroyBuilder(AgesDestructBuilder builder) => AgesCore.Check(Api.builder_destroy(Ctx, builder), "builder_destroy");

        sealed class Job
        {
            public DestructCollectionAsset asset;
            public SourceData source;
            public AgesDestructBuilder builder;
            public bool hasBuilder;
            public uint warnings;
            public RenderData render;
            public byte[] cooked;
            public ulong id;
            public DestructCollectionAsset.Hull[] hulls;
            public DestructCollectionAsset.PartHull[] partHulls;
            public int nodeCount;
            public string key;
            public Result result;
            public Exception error;
        }

        // The jobs that pass `which`, spread over `workers` threads; Busy while any runs. Each job runs on one thread start to end.
        static Task RunOnWorkers(Job[] jobs, int workers, Func<Job, bool> which, Action<Job> work)
        {
            var list = new List<Job>();
            foreach (var j in jobs) if (j != null && which(j)) list.Add(j);
            if (list.Count == 0) return Task.CompletedTask;
            Interlocked.Increment(ref s_Busy);
            int next = -1;
            var tasks = new Task[Mathf.Min(workers, list.Count)];
            for (int w = 0; w < tasks.Length; w++)
                tasks[w] = Task.Factory.StartNew(() =>
                {
                    for (int k; (k = Interlocked.Increment(ref next)) < list.Count;)
                    {
                        var j = list[k];
                        try { work(j); }
                        catch (Exception e) { j.error = e; }
                    }
                }, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
            return Task.WhenAll(tasks).ContinueWith(_ => Interlocked.Decrement(ref s_Busy), TaskContinuationOptions.ExecuteSynchronously);
        }

        static void Rethrow(Task task, Job[] jobs)
        {
            foreach (var j in jobs)
                if (j != null && j.error != null)
                    throw new InvalidOperationException($"building {j.asset.name} failed: {j.error.Message}", j.error);
        }

        // ---- cache ------------------------------------------------------------------------------------------------------

        static string CacheKey(SourceData d, DestructCollectionAsset a)
        {
            using var ms = new MemoryStream();
            using (var w = new BinaryWriter(ms, System.Text.Encoding.UTF8, true))
            {
                w.Write(CacheFormat); w.Write(AgesDestructH.AGES_DESTRUCT_API_MINOR); w.Write(AgesDestructH.AGES_DESTRUCT_STATE_SCHEMA);
                w.Write(d.position.Length); foreach (var v in d.position) { w.Write(v.x); w.Write(v.y); w.Write(v.z); }
                w.Write(d.normal.Length); foreach (var v in d.normal) { w.Write(v.x); w.Write(v.y); w.Write(v.z); }
                w.Write(d.uv.Length); foreach (var v in d.uv) { w.Write(v.x); w.Write(v.y); }
                w.Write(d.index.Length); foreach (var v in d.index) w.Write(v);
                w.Write(d.material.Length); foreach (var v in d.material) w.Write(v);
                w.Write(JsonUtility.ToJson(a.recipe));
                w.Write(JsonUtility.ToJson(a.settings ?? new DestructCookSettings()));
            }
            var bytes = ms.ToArray();
            // two independent 64-bit hashes: a collision needs both to collide
            ulong h1 = DestructSystem.Fnv64(bytes), h2 = 0x9E3779B97F4A7C15UL;
            foreach (byte b in bytes) h2 = unchecked((h2 ^ b) * 0x100000001B3UL + 0x632BE59BD9B4E019UL);
            return $"{h1:x16}{h2:x16}";
        }

        static string CachePath(string key) => Path.Combine(CacheDirectory, key.Substring(0, 2), key + ".agdc");

        static Result CacheRead(string key, DestructCollectionAsset a)
        {
            try
            {
                var path = CachePath(key);
                if (!File.Exists(path)) return null;
                using var r = new BinaryReader(File.OpenRead(path));
                if (r.ReadUInt32() != 0x43444741u || r.ReadInt32() != CacheFormat) return null;   // "AGDC"
                var res = new Result { cooked = r.ReadBytes(r.ReadInt32()), nodeCount = r.ReadInt32(), interiorMaterialId = r.ReadInt32(), warnings = r.ReadUInt32() };
                res.submeshMaterials = new int[r.ReadInt32()]; for (int i = 0; i < res.submeshMaterials.Length; i++) res.submeshMaterials[i] = r.ReadInt32();
                res.hulls = new DestructCollectionAsset.Hull[r.ReadInt32()];
                for (int i = 0; i < res.hulls.Length; i++) res.hulls[i] = new DestructCollectionAsset.Hull { blob = r.ReadBytes(r.ReadInt32()) };
                res.partHulls = new DestructCollectionAsset.PartHull[r.ReadInt32()];
                for (int i = 0; i < res.partHulls.Length; i++) res.partHulls[i] = new DestructCollectionAsset.PartHull { node = r.ReadInt32(), part = r.ReadInt32(), blob = r.ReadBytes(r.ReadInt32()) };
                var d = new RenderData();
                int vc = r.ReadInt32();
                d.positions = new Vector3[vc]; d.normals = new Vector3[vc]; d.uvs = new Vector2[vc]; d.nodes = new uint[vc];
                for (int i = 0; i < vc; i++)
                {
                    d.positions[i] = new Vector3(r.ReadSingle(), r.ReadSingle(), r.ReadSingle());
                    d.normals[i] = new Vector3(r.ReadSingle(), r.ReadSingle(), r.ReadSingle());
                    d.uvs[i] = new Vector2(r.ReadSingle(), r.ReadSingle());
                    d.nodes[i] = r.ReadUInt32();
                }
                d.indices = new int[r.ReadInt32()]; for (int i = 0; i < d.indices.Length; i++) d.indices[i] = r.ReadInt32();
                d.submeshes = new AgesDestructSubmesh[r.ReadInt32()];
                for (int i = 0; i < d.submeshes.Length; i++)
                    d.submeshes[i] = new AgesDestructSubmesh { first_index = r.ReadUInt32(), index_count = r.ReadUInt32(), material = r.ReadInt32() };
                if (r.ReadUInt32() != 0x444E4544u) return null;   // "DEND": a file cut short is a miss
                res.renderMesh = MakeMesh(d, out var _);
                res.renderMesh.name = a.name + " Pieces";
                return res;
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[ages:destruct] collection cache {key}: {e.Message} (built again)");
                return null;
            }
        }

        static void CacheWrite(string key, Result res, RenderData d)
        {
            try
            {
                var path = CachePath(key);
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                var tmp = path + "." + System.Diagnostics.Process.GetCurrentProcess().Id + ".tmp";
                using (var w = new BinaryWriter(File.Create(tmp)))
                {
                    w.Write(0x43444741u); w.Write(CacheFormat);
                    w.Write(res.cooked.Length); w.Write(res.cooked); w.Write(res.nodeCount); w.Write(res.interiorMaterialId); w.Write(res.warnings);
                    w.Write(res.submeshMaterials.Length); foreach (var m in res.submeshMaterials) w.Write(m);
                    w.Write(res.hulls.Length); foreach (var h in res.hulls) { w.Write(h.blob.Length); w.Write(h.blob); }
                    w.Write(res.partHulls.Length); foreach (var h in res.partHulls) { w.Write(h.node); w.Write(h.part); w.Write(h.blob.Length); w.Write(h.blob); }
                    w.Write(d.positions.Length);
                    for (int i = 0; i < d.positions.Length; i++)
                    {
                        var p = d.positions[i]; var n = d.normals[i]; var uv = d.uvs[i];
                        w.Write(p.x); w.Write(p.y); w.Write(p.z); w.Write(n.x); w.Write(n.y); w.Write(n.z); w.Write(uv.x); w.Write(uv.y); w.Write(d.nodes[i]);
                    }
                    w.Write(d.indices.Length); foreach (var ix in d.indices) w.Write(ix);
                    w.Write(d.submeshes.Length); foreach (var s in d.submeshes) { w.Write(s.first_index); w.Write(s.index_count); w.Write(s.material); }
                    w.Write(0x444E4544u);
                }
                File.Move(tmp, path);   // whole files only (two players filling one cache never see half a file)
            }
            catch (IOException) { }   // another process wrote it first, or the disk is full: the cache is only a shortcut
            catch (Exception e) { Debug.LogWarning($"[ages:destruct] collection cache {key} not written: {e.Message}"); }
        }
    }
}
