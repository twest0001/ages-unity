// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using Unity.Burst;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;

namespace Ages.Geometry
{
    internal enum OpKind
    {
        Boolean, SelfUnion, PlaneCut, FillHoles, Weld, Orient, Components, Extract, ConvexHull, Simplify, Remesh,
        Normals, Tangents, Unwrap, Pack, MarchingCubes, Solidify, Offset, DistanceField,
    }

    internal unsafe struct ExecBlock
    {
        public AgesGeomExec Exec;
        public AgesGeomReport Report;
        public int Cancel;
        public float Progress;
        public int Result;

        public void Reset(bool parallel)
        {
            fixed (ExecBlock* self = &this)
            {
                // `self` is unmanaged memory, so the pointers stay valid for the job.
                self->Cancel = 0;
                self->Progress = 0;
                self->Result = 0;
                self->Report = new AgesGeomReport { size = (uint)sizeof(AgesGeomReport), version = AgesGeomH.AGES_GEOM_REPORT_VERSION };
                self->Exec = new AgesGeomExec
                {
                    size = (uint)sizeof(AgesGeomExec),
                    version = AgesGeomH.AGES_GEOM_EXEC_VERSION,
                    flags = parallel ? AgesGeomH.AGES_GEOM_EXEC_PARALLEL : 0u,
                    cancel = &self->Cancel,
                    progress = &self->Progress,
                    report = &self->Report,
                };
            }
        }
    }

    internal static unsafe class OpCall
    {
        public static int Invoke(OpKind kind, ref ApiSlot<AgesGeomApi> slot, void* options, AgesGeomExec* exec)
        {
            void* ctx = slot.ctx;
            switch (kind)
            {
                case OpKind.Boolean: return slot.api.op_boolean(ctx, (AgesGeomBooleanOpts*)options, exec);
                case OpKind.SelfUnion: return slot.api.op_self_union(ctx, (AgesGeomSelfUnionOpts*)options, exec);
                case OpKind.PlaneCut: return slot.api.op_plane_cut(ctx, (AgesGeomPlaneCutOpts*)options, exec);
                case OpKind.FillHoles: return slot.api.op_fill_holes(ctx, (AgesGeomFillHolesOpts*)options, exec);
                case OpKind.Weld: return slot.api.op_weld(ctx, (AgesGeomWeldOpts*)options, exec);
                case OpKind.Orient: return slot.api.op_orient(ctx, (AgesGeomOrientOpts*)options, exec);
                case OpKind.Components: return slot.api.op_components(ctx, (AgesGeomComponentsOpts*)options, exec);
                case OpKind.Extract: return slot.api.op_extract(ctx, (AgesGeomExtractOpts*)options, exec);
                case OpKind.ConvexHull: return slot.api.op_convex_hull(ctx, (AgesGeomHullOpts*)options, exec);
                case OpKind.Simplify: return slot.api.op_simplify(ctx, (AgesGeomSimplifyOpts*)options, exec);
                case OpKind.Remesh: return slot.api.op_remesh(ctx, (AgesGeomRemeshOpts*)options, exec);
                case OpKind.Normals: return slot.api.op_normals(ctx, (AgesGeomNormalsOpts*)options, exec);
                case OpKind.Tangents: return slot.api.op_tangents(ctx, (AgesGeomTangentsOpts*)options, exec);
                case OpKind.Unwrap: return slot.api.op_unwrap(ctx, (AgesGeomUnwrapOpts*)options, exec);
                case OpKind.Pack: return slot.api.op_pack_uvs(ctx, (AgesGeomPackOpts*)options, exec);
                case OpKind.MarchingCubes: return slot.api.op_marching_cubes(ctx, (AgesGeomMarchingCubesOpts*)options, exec);
                case OpKind.Solidify: return slot.api.op_solidify(ctx, (AgesGeomSolidifyOpts*)options, exec);
                case OpKind.Offset: return slot.api.op_morphology(ctx, (AgesGeomMorphologyOpts*)options, exec);
                case OpKind.DistanceField: return slot.api.op_sdf(ctx, (AgesGeomSdfOpts*)options, exec);
                default: return AgesAbiH.AGES_ERR_UNSUPPORTED;
            }
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    internal unsafe struct GeometryOpJob : IJob
    {
        [Unity.Collections.LowLevel.Unsafe.NativeDisableUnsafePtrRestriction] public void* Options;
        [Unity.Collections.LowLevel.Unsafe.NativeDisableUnsafePtrRestriction] public ExecBlock* Block;
        public OpKind Kind;

        public void Execute() => Block->Result = OpCall.Invoke(Kind, ref GeomShared.Slot.Data, Options, &Block->Exec);
    }

    /// <summary>
    /// One operation on one or more meshes. Execute runs it now; Run schedules it as a
    /// job that waits for the meshes it uses. A request can be run again once finished,
    /// reusing its buffers.
    /// </summary>
    public sealed unsafe class GeometryRequest : IDisposable
    {
        readonly OpKind _kind;
        readonly AgesMesh[] _reads, _writes;
        readonly Action _onSuccess;
        IntPtr _memory;
        readonly void* _options;
        internal readonly ExecBlock* block;
        /// <summary>Two placements the options may point to.</summary>
        internal readonly AgesTransform* transforms;
        GeometryOp _op;

        public string Name { get; }

        GeometryRequest(OpKind kind, string name, AgesMesh[] reads, AgesMesh[] writes, int optionsSize, Action onSuccess)
        {
            _kind = kind;
            Name = name;
            _reads = reads;
            _writes = writes;
            _onSuccess = onSuccess;
            foreach (var m in reads) m.ThrowIfDisposed();
            foreach (var m in writes) m.ThrowIfDisposed();
            int blockSize = (sizeof(ExecBlock) + 15) & ~15;
            int transformSize = (2 * sizeof(AgesTransform) + 15) & ~15;
            _memory = Marshal.AllocHGlobal(blockSize + transformSize + optionsSize);
            block = (ExecBlock*)_memory;
            transforms = (AgesTransform*)((byte*)_memory + blockSize);
            _options = (byte*)_memory + blockSize + transformSize;
        }

        internal static GeometryRequest Create<T>(OpKind kind, string name, AgesMesh[] reads, AgesMesh[] writes, T options,
                                                  Action onSuccess = null) where T : unmanaged
        {
            var r = new GeometryRequest(kind, name, reads, writes, sizeof(T), onSuccess);
            *(T*)r._options = options;
            return r;
        }

        /// <summary>The options, to change between runs. T is the struct the request was made with.</summary>
        public ref T Options<T>() where T : unmanaged
        {
            ThrowIfPending();
            return ref *(T*)_options;
        }

        void ThrowIfPending()
        {
            if (_memory == IntPtr.Zero) throw new ObjectDisposedException(nameof(GeometryRequest));
            if (_op != null && !_op.IsFinished) throw new InvalidOperationException($"{Name} is still running");
        }

        /// <summary>
        /// Runs on this thread, after any job that uses the same meshes. `parallel` lets
        /// the library use the job system's workers; it has no effect inside a job.
        /// </summary>
        public GeometryReport Execute(bool parallel = true)
        {
            ThrowIfPending();
            var h = GeomSystem.Open();
            foreach (var m in _writes) m.Complete();
            foreach (var m in _reads) m.CompleteWriter();
            block->Reset(parallel && !JobsUtility.IsExecutingJob);
            block->Result = OpCall.Invoke(_kind, ref GeomShared.Slot.Data, _options, &block->Exec);
            AgesHost.DrainLog();
            return Finished();
        }

        /// <summary>Schedules the operation. Its report arrives when the returned op finishes.</summary>
        public GeometryOp Run(JobHandle dependsOn = default)
        {
            ThrowIfPending();
            var h = GeomSystem.Open();
            JobHandle after = dependsOn;
            foreach (var m in _reads)
            {
                m.ThrowIfDisposed();
                after = JobHandle.CombineDependencies(after, m.writer);
            }
            foreach (var m in _writes)
            {
                m.ThrowIfDisposed();
                after = JobHandle.CombineDependencies(after, m.writer, m.readers);
            }
            block->Reset(false); // a job must not wait on jobs
            var job = new GeometryOpJob { Kind = _kind, Options = _options, Block = block }.Schedule(after);
            foreach (var m in _reads) m.readers = JobHandle.CombineDependencies(m.readers, job);
            foreach (var m in _writes)
            {
                m.writer = job;
                m.readers = default;
            }
            h.BeginWork(); // hot swaps wait for the matching EndWork
            GeomSystem.Track(job);
            if (_op == null) _op = new GeometryOp(this);
            _op.Start(job);
            JobHandle.ScheduleBatchedJobs();
            return _op;
        }

        internal GeometryReport Finished()
        {
            ref var report = ref block->Report;
            int result = block->Result;
            if (result >= 0) _onSuccess?.Invoke();
            return new GeometryReport
            {
                Operation = Name,
                Result = result,
                Warnings = (GeometryWarnings)report.warnings,
                Count0 = report.counts[0],
                Count1 = report.counts[1],
                Count2 = report.counts[2],
                Count3 = report.counts[3],
                Value0 = report.values[0],
                Value1 = report.values[1],
            };
        }

        void Free()
        {
            if (_memory == IntPtr.Zero) return;
            Marshal.FreeHGlobal(_memory);
            _memory = IntPtr.Zero;
        }

        public void Dispose()
        {
            _op?.Complete();
            Free();
            GC.SuppressFinalize(this);
        }

        ~GeometryRequest() => Free(); // a running request is referenced by its op, so never finalised early
    }
}
