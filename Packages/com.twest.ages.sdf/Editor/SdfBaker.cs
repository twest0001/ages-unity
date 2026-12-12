// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bakes meshes in slices on the job system, with a cancellable
// Progress task; never a modal dialog.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sdf.Editor
{
    unsafe struct SdfBakeJob : IJobParallelFor
    {
        public const int Grain = 4; // brick cells per job index
        public AgesSdfBake bake;
        public int first, count;

        public void Execute(int index)
        {
            ref var slot = ref SdfShared.Slot.Data;
            int at = index * Grain;
            slot.api.bake_run(slot.ctx, bake, (uint)(first + at), (uint)math.min(Grain, count - at));
        }
    }

    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class SdfBaker
    {
        const int CellsPerSlice = 4096; // the jobs run on worker threads and the editor only polls them, so a slice is not a main-thread cost

        sealed class Operation
        {
            public SdfMeshAsset asset;
            public Hash128 hash;
            public AgesSdfBake bake;
            public int total, done, slice;
            public JobHandle job;
            public int progress;
            public bool cancelled;
        }

        static readonly List<Operation> s_Running = new List<Operation>();
        static readonly Queue<SdfMeshAsset> s_Queue = new Queue<SdfMeshAsset>();

        /// <summary>Raised on the main thread after a bake ends; the string is null on success.</summary>
        public static event Action<SdfMeshAsset, string> Finished;
        public static bool IsBusy => s_Running.Count > 0 || s_Queue.Count > 0;

        static SdfBaker()
        {
            // The jobs and the C# state do not survive a script reload.
            AssemblyReloadEvents.beforeAssemblyReload += CancelAll;
        }

        public static void Enqueue(SdfMeshAsset asset)
        {
            if (asset == null || s_Queue.Contains(asset) || s_Running.Exists(o => o.asset == asset)) return;
            s_Queue.Enqueue(asset);
            EditorApplication.update -= Tick;
            EditorApplication.update += Tick;
        }

        public static void CancelAll()
        {
            s_Queue.Clear();
            foreach (var op in s_Running.ToArray()) { op.cancelled = true; End(op, "cancelled"); }
            EndBatch(Progress.Status.Canceled);
        }

        /// <summary>Hash of what the blob depends on.</summary>
        public static Hash128 ContentHash(Mesh mesh, SdfBakeOptions options)
        {
            if (mesh == null) return new Hash128();
            using (var data = MeshUtility.AcquireReadOnlyMeshData(mesh))
            {
                Collect(data[0], out var positions, out var indices);
                var hash = HashOf(positions, indices, options);
                positions.Dispose();
                indices.Dispose();
                return hash;
            }
        }

        static Hash128 HashOf(NativeArray<Vector3> positions, NativeArray<uint> indices, SdfBakeOptions options)
        {
            var hash = new Hash128();
            hash.Append(options.voxelsPerMetre);
            hash.Append(options.resolutionScale);
            hash.Append(options.maxResolution);
            hash.Append(options.twoSided ? 1 : 0);
            hash.Append(AgesSdfH.AGES_SDF_ASSET_VERSION.ToString());
            hash.Append(positions);
            hash.Append(indices);
            return hash;
        }

        public static bool IsStale(SdfMeshAsset asset) =>
            asset.SourceMesh != null && (!asset.HasData || asset.ContentHash != ContentHash(asset.SourceMesh, asset.Options));

        // Positions and the triangle indices of every triangle submesh.
        static void Collect(Mesh.MeshData data, out NativeArray<Vector3> positions, out NativeArray<uint> indices)
        {
            positions = new NativeArray<Vector3>(data.vertexCount, Allocator.Persistent);
            data.GetVertices(positions);
            var all = new NativeList<uint>(Allocator.Temp);
            for (int s = 0; s < data.subMeshCount; ++s)
            {
                var sub = data.GetSubMesh(s);
                if (sub.topology != MeshTopology.Triangles || sub.indexCount == 0) continue;
                var part = new NativeArray<int>(sub.indexCount, Allocator.Temp);
                data.GetIndices(part, s, applyBaseVertex: true);
                for (int i = 0; i < part.Length; ++i) all.Add((uint)part[i]);
                part.Dispose();
            }
            indices = new NativeArray<uint>(all.AsArray(), Allocator.Persistent);
            all.Dispose();
        }

        // One entry in Background Tasks for the whole batch; each mesh is a child of it. Cancelling it cancels every bake.
        static int s_Batch = -1;
        static int s_BatchDone, s_BatchTotal;

        static int BatchProgress()
        {
            if (s_Batch >= 0 && Progress.Exists(s_Batch)) return s_Batch;
            s_BatchDone = 0;
            s_Batch = Progress.Start("Distance fields");
            Progress.RegisterCancelCallback(s_Batch, () => { CancelAll(); return true; });
            return s_Batch;
        }

        static void ReportBatch()
        {
            if (s_Batch < 0 || !Progress.Exists(s_Batch)) return;
            s_BatchTotal = s_BatchDone + s_Queue.Count + s_Running.Count;
            Progress.Report(s_Batch, s_BatchDone, Math.Max(1, s_BatchTotal), $"{s_BatchDone} of {s_BatchTotal}");
        }

        static void EndBatch(Progress.Status status)
        {
            if (s_Batch >= 0 && Progress.Exists(s_Batch)) Progress.Finish(s_Batch, status);
            s_Batch = -1;
        }

        static Operation Begin(SdfMeshAsset asset, out string error)
        {
            error = null;
            if (asset.SourceMesh == null) { error = "no source mesh"; return null; }
            if (!SdfSystem.TryOpen()) { error = SdfSystem.Error; return null; }
            var handle = SdfSystem.Handle;
            var options = asset.Options;

            var settings = new AgesSdfBakeSettings { size = (uint)sizeof(AgesSdfBakeSettings), version = AgesSdfH.AGES_SDF_BAKE_SETTINGS_VERSION };
            AgesCore.Check(handle.Api.default_bake_settings(handle.Context, &settings), "default_bake_settings");
            settings.voxels_per_unit = options.voxelsPerMetre;
            settings.resolution_scale = options.resolutionScale;
            settings.max_resolution = (uint)options.maxResolution;
            // Unity front faces: cross(b - a, c - a), the library's default.
            settings.flags = options.twoSided ? AgesSdfH.AGES_SDF_BAKE_TWO_SIDED : 0u;

            AgesSdfBake bake;
            Hash128 contentHash;
            using (var data = MeshUtility.AcquireReadOnlyMeshData(asset.SourceMesh))
            {
                Collect(data[0], out var positions, out var indices);
                contentHash = HashOf(positions, indices, options); // the mesh is read once per bake, not twice
                try
                {
                    var input = new AgesSdfMeshInput
                    {
                        size = (uint)sizeof(AgesSdfMeshInput),
                        version = AgesSdfH.AGES_SDF_MESH_INPUT_VERSION,
                        positions = AgesCore.ReadView(positions),
                        indices = AgesCore.ReadView(indices),
                    };
                    int r = handle.Api.bake_begin(handle.Context, &input, &settings, &bake); // copies the mesh
                    if (r != AgesAbiH.AGES_OK) { error = "bake_begin: " + AgesCore.ResultName(r); return null; }
                }
                finally
                {
                    positions.Dispose();
                    indices.Dispose();
                }
            }

            var info = new AgesSdfBakeInfo { size = (uint)sizeof(AgesSdfBakeInfo), version = AgesSdfH.AGES_SDF_BAKE_INFO_VERSION };
            AgesCore.Check(handle.Api.bake_info(handle.Context, bake, &info), "bake_info");
            handle.BeginWork(); // no swap while a bake is open
            return new Operation
            {
                asset = asset,
                hash = contentHash,
                bake = bake,
                total = (int)info.total_cells,
                progress = Progress.Start("Bake distance field: " + asset.name, null, Progress.Options.None, BatchProgress()),
            };
        }

        static void Schedule(Operation op)
        {
            op.slice = math.min(CellsPerSlice, op.total - op.done);
            var job = new SdfBakeJob { bake = op.bake, first = op.done, count = op.slice };
            op.job = job.Schedule((op.slice + SdfBakeJob.Grain - 1) / SdfBakeJob.Grain, 1);
        }

        static void Tick()
        {
            // One mesh at a time: a slice already uses every core.
            if (s_Running.Count == 0 && s_Queue.Count > 0)
            {
                var asset = s_Queue.Dequeue();
                string error = null;
                var next = asset != null ? Begin(asset, out error) : null;
                if (next == null)
                {
                    if (asset != null) Debug.LogError($"[ages:sdf] bake of '{asset.name}' failed: {error}", asset);
                    Finished?.Invoke(asset, error);
                }
                else
                {
                    var running = next;
                    Progress.RegisterCancelCallback(running.progress, () => { running.cancelled = true; return true; });
                    s_Running.Add(running);
                    Schedule(running);
                }
            }
            foreach (var op in s_Running.ToArray())
            {
                if (!op.job.IsCompleted) continue;
                op.job.Complete();
                op.done += op.slice;
                Progress.Report(op.progress, op.done, op.total);
                if (op.cancelled) End(op, "cancelled");
                else if (op.done < op.total) Schedule(op);
                else
                {
                    string error;
                    AssetDatabase.StartAssetEditing(); // the asset write of a finished bake, one batch per update
                    try { error = Write(op); }
                    finally { AssetDatabase.StopAssetEditing(); }
                    End(op, error);
                }
            }
            ReportBatch();
            if (!IsBusy)
            {
                EditorApplication.update -= Tick;
                EndBatch(Progress.Status.Succeeded);
            }
        }

        // Returns null on success.
        static string Write(Operation op)
        {
            var handle = SdfSystem.Handle;
            ulong size = 0;
            int r = handle.Api.bake_finish(handle.Context, op.bake, &size);
            if (r != AgesAbiH.AGES_OK) return "bake_finish: " + AgesCore.ResultName(r);
            var blob = new byte[checked((int)size)];
            fixed (byte* data = blob)
            {
                var view = new AgesView { data = data, count = size, stride = 1 };
                r = handle.Api.bake_read(handle.Context, op.bake, &view);
            }
            if (r != AgesAbiH.AGES_OK) return "bake_read: " + AgesCore.ResultName(r);
            Undo.RecordObject(op.asset, "Bake distance field");
            op.asset.SetBake(blob, op.hash);
            EditorUtility.SetDirty(op.asset);
            AssetDatabase.SaveAssetIfDirty(op.asset);
            return null;
        }

        static void End(Operation op, string error)
        {
            op.job.Complete();
            var handle = SdfSystem.Handle;
            handle.Api.bake_destroy(handle.Context, op.bake);
            handle.EndWork();
            s_Running.Remove(op);
            ++s_BatchDone;
            Progress.Finish(op.progress, error == null ? Progress.Status.Succeeded
                : op.cancelled ? Progress.Status.Canceled : Progress.Status.Failed);
            if (error != null && !op.cancelled) Debug.LogError($"[ages:sdf] bake of '{op.asset.name}' failed: {error}", op.asset);
            Finished?.Invoke(op.asset, error);
        }
    }
}
