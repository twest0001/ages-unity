// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Threading;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// A scheduled operation. Finishing (on the main thread, once the job is done) reads
    /// the report and raises Completed; it happens by itself every frame and editor
    /// update, or when Complete is called. Nothing throws on a worker thread: a failure
    /// is a report that did not succeed.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class GeometryOp
    {
        static readonly List<GeometryOp> s_Pending = new List<GeometryOp>();

        readonly GeometryRequest _request;
        bool _pending;

        public JobHandle JobHandle { get; private set; }
        public string Name => _request.Name;
        /// <summary>Valid once IsFinished.</summary>
        public GeometryReport Report { get; private set; }
        public bool IsFinished => !_pending;
        /// <summary>The job is done; Complete will not block.</summary>
        public bool IsDone => !_pending || JobHandle.IsCompleted;
        /// <summary>0 to 1.</summary>
        public float Progress => _pending ? Volatile.Read(ref _request.block->Progress) : 1f;

        public event Action<GeometryOp> Completed;

        internal GeometryOp(GeometryRequest request) => _request = request;

        internal void Start(JobHandle job)
        {
            JobHandle = job;
            Report = default;
            _pending = true;
            s_Pending.Add(this);
        }

        /// <summary>Asks the operation to stop. It then finishes as cancelled, leaving the meshes unchanged.</summary>
        public void Cancel()
        {
            if (_pending) Volatile.Write(ref _request.block->Cancel, 1);
        }

        /// <summary>Blocks until the job is done and returns the report.</summary>
        public GeometryReport Complete()
        {
            if (_pending) Finish();
            return Report;
        }

        void Finish()
        {
            JobHandle.Complete();
            _pending = false;
            s_Pending.Remove(this);
            GeomSystem.Handle.EndWork();
            AgesHost.DrainLog();
            Report = _request.Finished();
            try { Completed?.Invoke(this); }
            catch (Exception e) { Debug.LogException(e); }
        }

        /// <summary>Operations scheduled and not yet finished.</summary>
        public static int PendingCount => s_Pending.Count;

        internal static void Pump()
        {
            for (int i = s_Pending.Count - 1; i >= 0; i--)
            {
                if (i >= s_Pending.Count) continue; // a Completed handler finished others
                var op = s_Pending[i];
                if (op.JobHandle.IsCompleted) op.Finish();
            }
        }
    }
}
