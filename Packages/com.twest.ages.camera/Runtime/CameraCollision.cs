// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Cameras
{
    /// <summary>One batch of the library's sphere sweeps as SpherecastCommands.</summary>
    sealed class CameraCollision : IDisposable
    {
        const int MaxHits = 8; // room to skip the subject's own colliders

        NativeArray<AgesCameraQuery> _queries;
        NativeArray<SpherecastCommand> _commands;
        NativeArray<RaycastHit> _hits;
        NativeArray<AgesCameraQueryResult> _results;
        JobHandle _job;
        int _count;

        public NativeArray<AgesCameraQuery> Queries(int capacity)
        {
            AgesCore.Reserve(ref _queries, capacity);
            return _queries;
        }

        public void Schedule(int count)
        {
            _job.Complete();
            _count = count;
            if (count == 0) return;
            AgesCore.Reserve(ref _commands, count);
            AgesCore.Reserve(ref _hits, count * MaxHits);
            for (int i = 0; i < count; i++)
            {
                var q = _queries[i];
                var start = new Vector3(q.start.x, q.start.y, q.start.z);
                var sweep = new Vector3(q.end.x, q.end.y, q.end.z) - start;
                float length = sweep.magnitude;
                var parameters = new QueryParameters(unchecked((int)q.mask), false, QueryTriggerInteraction.Ignore, false);
                _commands[i] = new SpherecastCommand(start, q.radius, length > 1e-5f ? sweep / length : Vector3.forward, parameters, length);
            }
            _job = SpherecastCommand.ScheduleBatch(_commands.GetSubArray(0, count), _hits.GetSubArray(0, count * MaxHits), 1, MaxHits);
        }

        /// <summary>Completes the batch. `owners` maps a context id to the transform whose colliders are ignored.</summary>
        public NativeArray<AgesCameraQueryResult> Collect(Dictionary<ulong, Transform> owners, out int count)
        {
            _job.Complete();
            count = _count;
            _count = 0;
            AgesCore.Reserve(ref _results, count);
            for (int i = 0; i < count; i++)
            {
                var q = _queries[i];
                owners.TryGetValue(q.context.id, out var owner);
                float length = _commands[i].distance;
                float nearest = float.MaxValue;
                for (int h = 0; h < MaxHits; h++)
                {
                    var hit = _hits[i * MaxHits + h];
                    var collider = hit.collider;
                    if (!collider) break; // the first empty slot ends the list
                    if (owner && collider.transform.IsChildOf(owner)) continue;
                    nearest = Mathf.Min(nearest, hit.distance); // 0 when it starts overlapping
                }
                bool found = nearest <= length;
                _results[i] = new AgesCameraQueryResult
                {
                    id = q.id,
                    fraction = found && length > 1e-5f ? Mathf.Clamp01(nearest / length) : 0f,
                    flags = found ? AgesCameraH.AGES_CAMERA_RESULT_HIT : 0u,
                };
            }
            return _results;
        }

        public void Dispose()
        {
            _job.Complete();
            _count = 0;
            if (_queries.IsCreated) _queries.Dispose();
            if (_commands.IsCreated) _commands.Dispose();
            if (_hits.IsCreated) _hits.Dispose();
            if (_results.IsCreated) _results.Dispose();
        }
    }
}
