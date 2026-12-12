// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Anim
{
    /// <summary>evaluate_range over a slice of the players.</summary>
    [BurstCompile]
    public unsafe struct AgesEvaluateJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesAnimFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesAnimLibrary.Slot.Data;
            slot.api.evaluate_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    /// <summary>Source stage: every AgesAnimator's player, evaluated in one batch.</summary>
    public sealed unsafe class AgesPlayersStage : IAgesStage, IDisposable
    {
        const int MaxEvents = 8;
        public int Order => AgesStageOrder.Players;

        readonly List<AgesAnimator> _animators = new List<AgesAnimator>();
        NativeArray<AgesAnimPlayer> _players;
        NativeArray<uint> _poseOffsets, _curveOffsets, _eventCounts;
        NativeArray<AgesTransform> _rootMotion;
        NativeArray<float> _curves;
        NativeArray<AgesAnimEvent> _events;
        NativeList<AgesAnimPlayCmd> _plays;
        NativeList<AgesAnimParamCmd> _params;
        AgesAnimFrame* _frame;

        public void Add(AgesAnimator a)
        {
            if (!_animators.Contains(a)) _animators.Add(a);
        }

        public void Remove(AgesAnimator a) => _animators.Remove(a);

        public void Prepare(AgesFrame frame)
        {
            int n = _animators.Count;
            if (!_plays.IsCreated)
            {
                _plays = new NativeList<AgesAnimPlayCmd>(Allocator.Persistent);
                _params = new NativeList<AgesAnimParamCmd>(Allocator.Persistent);
                _frame = (AgesAnimFrame*)UnsafeUtility.Malloc(sizeof(AgesAnimFrame), 16, Allocator.Persistent);
            }
            if (n == 0) return;
            _plays.Clear();
            _params.Clear();
            int curves = 0;
            foreach (var a in _animators)
            {
                a.TakeCommands(_plays, _params);
                curves += a.CurveCount;
            }
            var handle = AgesAnimLibrary.Handle;
            handle.Complete();
            if (_plays.Length > 0 || _params.Length > 0)
            {
                uint failed = 0;
                handle.Api.apply_commands(handle.Context, _plays.GetUnsafePtr(), (uint)_plays.Length,
                    _params.GetUnsafePtr(), (uint)_params.Length, &failed);
            }

            AgesCore.Reserve(ref _players, n);
            AgesCore.Reserve(ref _poseOffsets, n);
            AgesCore.Reserve(ref _curveOffsets, n);
            AgesCore.Reserve(ref _eventCounts, n);
            AgesCore.Reserve(ref _rootMotion, n);
            AgesCore.Reserve(ref _curves, curves);
            AgesCore.Reserve(ref _events, n * MaxEvents);
            int curve = 0;
            for (int i = 0; i < n; i++)
            {
                var a = _animators[i];
                a.StageIndex = i;
                _players[i] = a.Player;
                _poseOffsets[i] = (uint)a.PoseOffset;
                _curveOffsets[i] = (uint)curve;
                curve += a.CurveCount;
            }
        }

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            int n = _animators.Count;
            if (n == 0) return dependsOn;
            *_frame = new AgesAnimFrame
            {
                size = (uint)sizeof(AgesAnimFrame),
                version = AgesAnimH.AGES_ANIM_FRAME_VERSION,
                dt = frame.DeltaTime,
                players = (AgesAnimPlayer*)_players.GetUnsafePtr(),
                player_count = (ulong)n,
                poses = frame.PosePointer,
                pose_offsets = (uint*)_poseOffsets.GetUnsafePtr(),
                root_motion = (AgesTransform*)_rootMotion.GetUnsafePtr(),
                curves = (float*)_curves.GetUnsafePtr(),
                curve_offsets = (uint*)_curveOffsets.GetUnsafePtr(),
                events = (AgesAnimEvent*)_events.GetUnsafePtr(),
                event_counts = (uint*)_eventCounts.GetUnsafePtr(),
                max_events_per_player = MaxEvents,
            };
            int batches = AgesRange.Batches(n);
            var job = new AgesEvaluateJob { Frame = _frame, Items = n, Batches = batches }.Schedule(batches, 1, dependsOn);
            AgesAnimLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame)
        {
            for (int i = 0; i < _animators.Count; i++)
            {
                var a = _animators[i];
                if (a.StageIndex != i) continue;
                uint count = _eventCounts[i];
                a.ReadResults(_rootMotion[i], _curves, (int)_curveOffsets[i], _events, i * MaxEvents,
                    (int)Math.Min(count, MaxEvents), count > MaxEvents);
            }
        }

        public void Dispose()
        {
            if (_players.IsCreated) _players.Dispose();
            if (_poseOffsets.IsCreated) _poseOffsets.Dispose();
            if (_curveOffsets.IsCreated) _curveOffsets.Dispose();
            if (_eventCounts.IsCreated) _eventCounts.Dispose();
            if (_rootMotion.IsCreated) _rootMotion.Dispose();
            if (_curves.IsCreated) _curves.Dispose();
            if (_events.IsCreated) _events.Dispose();
            if (_plays.IsCreated)
            {
                _plays.Dispose();
                _params.Dispose();
                UnsafeUtility.Free(_frame, Allocator.Persistent);
                _frame = null;
            }
        }
    }
}
