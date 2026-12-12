// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The return type of async ability scripts. The state machine box and its resume
// delegate are pooled per method, so awaiting allocates nothing once warm.
using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using UnityEngine;

namespace Ages.Ability
{
    [AsyncMethodBuilder(typeof(AbilityTaskBuilder))]
    public readonly struct AbilityTask { }

    public struct AbilityTaskBuilder
    {
        abstract class Box
        {
            public abstract void Return();
        }

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a pool of finished boxes
        sealed class Box<TStateMachine> : Box where TStateMachine : IAsyncStateMachine
        {
            static readonly Stack<Box<TStateMachine>> s_Free = new Stack<Box<TStateMachine>>();
            public TStateMachine Machine;
            public readonly Action Resume;
            Box() => Resume = () => Machine.MoveNext();

            public static Box<TStateMachine> Rent() => s_Free.Count > 0 ? s_Free.Pop() : new Box<TStateMachine>();

            public override void Return()
            {
                Machine = default;
                s_Free.Push(this);
            }
        }

        Box _box;

        public static AbilityTaskBuilder Create() => default;
        public AbilityTask Task => default;

        public void Start<TStateMachine>(ref TStateMachine machine) where TStateMachine : IAsyncStateMachine => machine.MoveNext();
        public void SetStateMachine(IAsyncStateMachine machine) { }
        public void SetResult() => Done();

        public void SetException(Exception e)
        {
            Debug.LogException(e);
            Done();
        }

        void Done()
        {
            var box = _box;
            _box = null;
            box?.Return();
        }

        public void AwaitOnCompleted<TAwaiter, TStateMachine>(ref TAwaiter awaiter, ref TStateMachine machine)
            where TAwaiter : INotifyCompletion where TStateMachine : IAsyncStateMachine
        {
            var box = _box as Box<TStateMachine>;
            if (box == null)
            {
                box = Box<TStateMachine>.Rent();
                _box = box;              // before the copy: the builder lives in the machine
                box.Machine = machine;
            }
            awaiter.OnCompleted(box.Resume);
        }

        public void AwaitUnsafeOnCompleted<TAwaiter, TStateMachine>(ref TAwaiter awaiter, ref TStateMachine machine)
            where TAwaiter : ICriticalNotifyCompletion where TStateMachine : IAsyncStateMachine =>
            AwaitOnCompleted(ref awaiter, ref machine);
    }
}
