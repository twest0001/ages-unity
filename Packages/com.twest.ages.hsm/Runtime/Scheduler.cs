// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Hsm
{
    public enum TaskStatus { Running, Succeeded, Failed }

    /// <summary>Host code behind a task kind. Called on the main thread only.</summary>
    public interface IStateTask
    {
        TaskStatus Enter(in TaskContext context);
        TaskStatus Tick(in TaskContext context, float deltaTime);
        void Exit(in TaskContext context);
    }

    public readonly unsafe struct TaskContext
    {
        public readonly AgesHsmInstance Instance;
        public readonly ulong User;
        public readonly uint State;
        public readonly uint TaskIndex;
        public readonly uint ParamOffset;
        public readonly uint ParamCount;
        /// <summary>Which entry of the task this is. A result is only accepted for the current one.</summary>
        public readonly uint Activation;

        public TaskContext(in AgesHsmCmd cmd, ulong user)
        {
            Instance = cmd.inst;
            User = user;
            State = cmd.state;
            TaskIndex = cmd.task_index;
            ParamOffset = cmd.param_offset;
            ParamCount = cmd.param_count;
            Activation = cmd.activation;
        }

        uint Bits(int i)
        {
            if ((uint)i >= ParamCount) throw new ArgumentOutOfRangeException(nameof(i));
            var h = HsmSystem.Handle;
            uint bits;
            AgesCore.Check(h.Api.params_read(h.Context, Instance, ParamOffset + (uint)i, 1, &bits), "params_read");
            return bits;
        }

        public float Float(int i)
        {
            uint b = Bits(i);
            return *(float*)&b;
        }

        public int Int(int i) => unchecked((int)Bits(i));
    }

    /// <summary>
    /// Drives instances from the main thread: sends queued inputs, runs the tick
    /// job, dispatches its commands to tasks and collects their results. Task
    /// results, events and parameter writes take effect on the next tick.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public sealed unsafe class HsmScheduler : IDisposable
    {
        public static readonly List<HsmScheduler> Live = new List<HsmScheduler>();

        struct Active
        {
            public IStateTask Task;
            public TaskContext Context;
            public bool Done;
        }

        readonly Dictionary<uint, IStateTask> _tasks = new Dictionary<uint, IStateTask>();
        readonly Dictionary<ulong, ulong> _users = new Dictionary<ulong, ulong>();
        readonly List<ulong> _instances = new List<ulong>();
        readonly List<Active> _active = new List<Active>();
        readonly Dictionary<(ulong, uint), int> _activeIndex = new Dictionary<(ulong, uint), int>();
        readonly List<AgesHsmParamWrite> _writes = new List<AgesHsmParamWrite>();
        readonly List<AgesHsmEventIn> _events = new List<AgesHsmEventIn>();
        readonly List<AgesHsmTaskResult> _results = new List<AgesHsmTaskResult>();
        NativeArray<AgesHsmCmd> _commands;
        NativeArray<uint> _commandCounts;
        NativeArray<int> _status;

        public int BatchSize = 64;
        public IReadOnlyList<ulong> Instances => _instances;
        public long CommandsDispatched { get; private set; }
        public bool RanAsBurst => _status.IsCreated && _status[1] == 1;

        static SystemHandle<AgesHsmApi> System => HsmSystem.Handle;

        public HsmScheduler()
        {
            HsmSystem.Open();
            _status = new NativeArray<int>(2, Allocator.Persistent);
            Live.Add(this);
        }

        public void RegisterTask(string kind, IStateTask task) => _tasks[AgesCore.NameId(kind)] = task;

        /// <summary>Registers the asset and creates an instance that starts on the next tick.</summary>
        public AgesHsmInstance Create(StateMachineAsset asset, ulong user)
        {
            asset.Register();
            return Create(asset.Id, user);
        }

        public AgesHsmInstance Create(ulong assetId, ulong user)
        {
            System.Complete();
            AgesHsmInstance inst;
            AgesCore.Check(System.Api.instance_create(System.Context, assetId, user, &inst), "instance_create");
            _users[inst.id] = user;
            _instances.Add(inst.id);
            return inst;
        }

        public void Destroy(AgesHsmInstance inst)
        {
            for (int i = _active.Count - 1; i >= 0; i--)
                if (i < _active.Count && _active[i].Context.Instance.id == inst.id)
                {
                    _active[i].Task?.Exit(_active[i].Context);
                    RemoveActive(i);
                }
            _users.Remove(inst.id);
            _instances.Remove(inst.id);
            if (!System.IsAttached) return;
            System.Complete();
            System.Api.instance_destroy(System.Context, inst);
        }

        public void SetFloat(AgesHsmInstance inst, int index, float value) =>
            _writes.Add(new AgesHsmParamWrite { inst = inst, index = (uint)index, bits = *(uint*)&value });

        public void SetInt(AgesHsmInstance inst, int index, int value) =>
            _writes.Add(new AgesHsmParamWrite { inst = inst, index = (uint)index, bits = unchecked((uint)value) });

        public void PostEvent(AgesHsmInstance inst, string eventName, ulong payload = 0) =>
            _events.Add(new AgesHsmEventIn { inst = inst, event_id = AgesCore.NameId(eventName), payload = payload });

        /// <summary>One frame. Inputs, tick job, commands, running tasks.</summary>
        public void Tick(float deltaTime)
        {
            System.Complete();
            Flush();
            uint count;
            AgesCore.Check(System.Api.instance_count(System.Context, &count), "instance_count");
            if (count > 0)
            {
                int batches = ((int)count + BatchSize - 1) / BatchSize;
                AgesCore.Reserve(ref _commands, batches * BatchSize * HsmTickJob.MaxCommands);
                AgesCore.Reserve(ref _commandCounts, batches);
                _status[0] = 0;
                var job = new HsmTickJob
                {
                    DeltaTime = deltaTime, Count = (int)count, BatchSize = BatchSize,
                    Commands = _commands, CommandCounts = _commandCounts, Status = _status,
                };
                System.AddDependency(job.Schedule(batches, 1));
                System.Complete();
                AgesCore.Check(_status[0], "tick_range");
                var commands = (AgesHsmCmd*)_commands.GetUnsafeReadOnlyPtr();
                for (int b = 0; b < batches; b++)
                    for (int i = 0; i < (int)_commandCounts[b]; i++)
                        Dispatch(commands[b * BatchSize * HsmTickJob.MaxCommands + i]);
            }
            UpdateTasks(deltaTime);
        }

        void Flush()
        {
            // Entries for instances destroyed since they were queued are skipped by
            // the library, which then reports INVALID_HANDLE for the batch.
            if (_writes.Count > 0)
            {
                fixed (AgesHsmParamWrite* p = _writes.ToArray())
                    Report(System.Api.params_write(System.Context, p, (uint)_writes.Count), "params_write");
                _writes.Clear();
            }
            if (_events.Count > 0)
            {
                fixed (AgesHsmEventIn* p = _events.ToArray())
                    Report(System.Api.events_post(System.Context, p, (uint)_events.Count), "events_post");
                _events.Clear();
            }
            if (_results.Count > 0)
            {
                fixed (AgesHsmTaskResult* p = _results.ToArray())
                    Report(System.Api.task_results(System.Context, p, (uint)_results.Count), "task_results");
                _results.Clear();
            }
        }

        static void Report(int result, string what)
        {
            if (result < 0 && result != AgesAbiH.AGES_ERR_INVALID_HANDLE)
                Debug.LogWarning($"[ages] hsm {what}: {AgesCore.ResultName(result)}");
        }

        void Dispatch(in AgesHsmCmd cmd)
        {
            CommandsDispatched++;
            if (cmd.kind != AgesHsmH.AGES_HSM_CMD_TASK_ENTER && cmd.kind != AgesHsmH.AGES_HSM_CMD_TASK_EXIT) return;
            if (!_users.TryGetValue(cmd.inst.id, out ulong user)) return; // another scheduler's instance
            var key = (cmd.inst.id, cmd.task_index);
            if (_activeIndex.TryGetValue(key, out int at))
            {
                var old = _active[at];
                old.Task?.Exit(old.Context);
                RemoveActive(at);
            }
            if (cmd.kind != AgesHsmH.AGES_HSM_CMD_TASK_ENTER) return;
            if (!_tasks.TryGetValue(cmd.task_kind, out var task))
            {
                Debug.LogWarning($"[ages] hsm: no IStateTask for task kind {cmd.task_kind}; it stays running");
                return;
            }
            var context = new TaskContext(cmd, user);
            var status = task.Enter(context);
            _activeIndex[key] = _active.Count;
            _active.Add(new Active { Task = task, Context = context, Done = status != TaskStatus.Running });
            if (status != TaskStatus.Running) Queue(context, status);
        }

        void UpdateTasks(float deltaTime)
        {
            for (int i = 0; i < _active.Count; i++)
            {
                var a = _active[i];
                if (a.Done) continue;
                var status = a.Task.Tick(a.Context, deltaTime);
                if (status == TaskStatus.Running) continue;
                a.Done = true;
                _active[i] = a;
                Queue(a.Context, status);
            }
        }

        void Queue(in TaskContext c, TaskStatus status) => _results.Add(new AgesHsmTaskResult
        {
            inst = c.Instance,
            task_index = c.TaskIndex,
            activation = c.Activation,
            status = status == TaskStatus.Succeeded ? AgesHsmH.AGES_HSM_TASK_SUCCEEDED : AgesHsmH.AGES_HSM_TASK_FAILED,
        });

        void RemoveActive(int at)
        {
            _activeIndex.Remove((_active[at].Context.Instance.id, _active[at].Context.TaskIndex));
            int last = _active.Count - 1;
            if (at != last)
            {
                _active[at] = _active[last];
                _activeIndex[(_active[at].Context.Instance.id, _active[at].Context.TaskIndex)] = at;
            }
            _active.RemoveAt(last);
        }

        public void Dispose()
        {
            Live.Remove(this);
            if (_commands.IsCreated) _commands.Dispose();
            if (_commandCounts.IsCreated) _commandCounts.Dispose();
            if (_status.IsCreated) _status.Dispose();
        }
    }
}
