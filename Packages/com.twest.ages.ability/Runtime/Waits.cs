// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using UnityEngine;

namespace Ages.Ability
{
    public enum WaitKind { Delay, GameplayEvent, TagAdded, TagRemoved, AttributeChange, InputRelease, ConfirmCancel, EffectRemoved }

    /// <summary>What an await returns. Ok is false when the activation ended first.</summary>
    public struct WaitResult
    {
        public bool Ok;
        /// <summary>Confirm/cancel waits: true for confirm.</summary>
        public bool Confirmed;
        /// <summary>The event that completed the wait (zero for delays).</summary>
        public AgesAbEvent Event;
    }

    public readonly struct AbilityWait
    {
        readonly WaitScheduler _scheduler;
        readonly int _slot;

        internal AbilityWait(WaitScheduler scheduler, int slot)
        {
            _scheduler = scheduler;
            _slot = slot;
        }

        public Awaiter GetAwaiter() => new Awaiter(_scheduler, _slot);

        public readonly struct Awaiter : ICriticalNotifyCompletion
        {
            readonly WaitScheduler _scheduler;
            readonly int _slot;

            internal Awaiter(WaitScheduler scheduler, int slot)
            {
                _scheduler = scheduler;
                _slot = slot;
            }

            /// <summary>A wait on a dead activation completes at once with Ok false.</summary>
            public bool IsCompleted => _slot < 0;
            public void OnCompleted(Action continuation) => _scheduler.SetContinuation(_slot, continuation);
            public void UnsafeOnCompleted(Action continuation) => OnCompleted(continuation);
            public WaitResult GetResult() => _slot < 0 ? default : _scheduler.Take(_slot);
        }
    }

    /// <summary>Pending waits in one array with a free list; nothing is allocated per wait once it has grown.</summary>
    public sealed class WaitScheduler
    {
        struct Slot
        {
            public bool Used, Done;
            public WaitKind Kind;
            public ulong Activation, Actor, Handle;
            public uint Key;
            public double Deadline;
            public Action Continuation;
            public WaitResult Result;
        }

        Slot[] _slots = new Slot[64];
        int[] _free = new int[64];
        int _freeCount, _high;
        readonly List<int> _ready = new List<int>(64);

        public int Pending => _high - _freeCount;

        internal AbilityWait Add(WaitKind kind, ulong activation, ulong actor, uint key = 0, ulong handle = 0, double deadline = 0)
        {
            int i;
            if (_freeCount > 0) i = _free[--_freeCount];
            else
            {
                if (_high == _slots.Length)
                {
                    Array.Resize(ref _slots, _high * 2);
                    Array.Resize(ref _free, _high * 2);
                }
                i = _high++;
            }
            _slots[i] = new Slot
            {
                Used = true, Kind = kind, Activation = activation, Actor = actor, Key = key, Handle = handle, Deadline = deadline,
            };
            return new AbilityWait(this, i);
        }

        internal void SetContinuation(int slot, Action continuation) => _slots[slot].Continuation = continuation;

        internal WaitResult Take(int slot)
        {
            var result = _slots[slot].Result;
            _slots[slot] = default;
            _free[_freeCount++] = slot;
            return result;
        }

        void Complete(int i, in WaitResult result)
        {
            if (_slots[i].Done) return;
            _slots[i].Done = true;
            _slots[i].Result = result;
            _ready.Add(i);
        }

        /// <summary>Completes the delays that are due at <paramref name="now"/>.</summary>
        internal void Advance(double now)
        {
            for (int i = 0; i < _high; i++)
                if (_slots[i].Used && !_slots[i].Done && _slots[i].Kind == WaitKind.Delay && _slots[i].Deadline <= now)
                    Complete(i, new WaitResult { Ok = true });
            Run();
        }

        internal void OnEvent(in AgesAbEvent e)
        {
            for (int i = 0; i < _high; i++)
            {
                ref var s = ref _slots[i];
                if (!s.Used || s.Done) continue;
                bool hit = false;
                switch (s.Kind)
                {
                    case WaitKind.GameplayEvent:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_GAMEPLAY_EVENT && e.actor.id == s.Actor && e.tag == s.Key;
                        break;
                    case WaitKind.TagAdded:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_TAG_CHANGED && e.actor.id == s.Actor && e.tag == s.Key && e.i0 > 0 && e.i1 == 0;
                        break;
                    case WaitKind.TagRemoved:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_TAG_CHANGED && e.actor.id == s.Actor && e.tag == s.Key && e.i0 == 0;
                        break;
                    case WaitKind.AttributeChange:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_ATTRIBUTE_CHANGED && e.actor.id == s.Actor && e.tag == s.Key;
                        break;
                    case WaitKind.InputRelease:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_INPUT && e.handle == s.Activation && e.i1 == 0;
                        break;
                    case WaitKind.EffectRemoved:
                        hit = e.kind == AgesAbilityH.AGES_AB_EV_EFFECT_REMOVED && e.handle == s.Handle;
                        break;
                }
                if (hit) Complete(i, new WaitResult { Ok = true, Event = e });
            }
            Run();
        }

        internal void Confirm(ulong actor, bool confirmed)
        {
            for (int i = 0; i < _high; i++)
                if (_slots[i].Used && _slots[i].Kind == WaitKind.ConfirmCancel && _slots[i].Actor == actor)
                    Complete(i, new WaitResult { Ok = true, Confirmed = confirmed });
            Run();
        }

        /// <summary>Resumes every wait of an ended activation with Ok false.</summary>
        internal void Cancel(ulong activation)
        {
            for (int i = 0; i < _high; i++)
                if (_slots[i].Used && _slots[i].Activation == activation) Complete(i, default);
            Run();
        }

        bool _running;

        // Continuations may add waits, end activations and so complete more: one flat loop.
        void Run()
        {
            if (_running) return;
            _running = true;
            try
            {
                for (int n = 0; n < _ready.Count; n++)
                {
                    var continuation = _slots[_ready[n]].Continuation;
                    if (continuation == null) { Take(_ready[n]); continue; }
                    try { continuation(); }
                    catch (Exception e) { Debug.LogException(e); }
                }
                _ready.Clear();
            }
            finally { _running = false; }
        }

        internal void Clear()
        {
            Array.Clear(_slots, 0, _slots.Length);
            _ready.Clear();
            _freeCount = _high = 0;
        }
    }
}
