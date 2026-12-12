// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Custom
{
    /// <summary>
    /// Builds queued characters, one at a time: each frame one job runs the build for
    /// <see cref="BudgetMilliseconds"/>. Every other call into the library waits for that job
    /// first, since those are MAIN calls. Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class CustomCharacterWorld
    {
        /// <summary>Time a build may take per frame; 0 = finish in one frame.</summary>
        public static float BudgetMilliseconds = 4f;

        static readonly List<CustomCharacter> s_Queue = new List<CustomCharacter>();
        static readonly HashSet<CustomCharacter> s_Instances = new HashSet<CustomCharacter>();
        static CustomCharacter s_Active;
        static AgesCustomBuild s_Build;
        static JobHandle s_Job;
        static NativeReference<int> s_Result;
        static NativeReference<AgesCustomBuildStatus> s_Status;
        static bool s_Subscribed;

        public static int QueuedCount => s_Queue.Count;
        public static CustomCharacter Active => s_Active;
        public static IReadOnlyCollection<CustomCharacter> Characters => s_Instances;

        struct StepJob : IJob
        {
            public AgesCustomBuild build;
            public ulong budgetNs;
            public NativeReference<int> result;
            public NativeReference<AgesCustomBuildStatus> status;

            public void Execute()
            {
                ref var slot = ref CustomShared.Slot.Data;
                var s = status.Value;
                result.Value = slot.api.build_step(slot.ctx, build, budgetNs, null, &s);
                status.Value = s;
            }
        }

        internal static void Add(CustomCharacter character)
        {
            Subscribe();
            if (!s_Queue.Contains(character)) s_Queue.Add(character);
        }

        internal static void Remove(CustomCharacter character)
        {
            s_Queue.Remove(character);
            ReleaseInstance(character);
        }

        static void Subscribe()
        {
            if (s_Subscribed) return;
            s_Subscribed = true;
            CustomLibrary.BuildsLost += OnBuildsLost;
            CustomLibrary.Unloaded += OnUnloaded;
        }

        static void Wait() => CustomLibrary.Handle.Complete();

        static void DisposeJobData()
        {
            if (s_Result.IsCreated) s_Result.Dispose();
            if (s_Status.IsCreated) s_Status.Dispose();
        }

        /// <summary>Releases the active build, if any. The library must be open.</summary>
        static void EndBuild(bool release)
        {
            if (s_Active == null) return;
            s_Job.Complete();
            if (release)
            {
                Wait();
                var h = CustomLibrary.Handle;
                h.Api.build_release(h.Context, s_Build);
            }
            DisposeJobData();
            s_Active = null;
        }

        internal static void ReleaseInstance(CustomCharacter character)
        {
            var h = CustomLibrary.Handle;
            if (s_Active == character) EndBuild(h.IsAttached);
            if (character.InstanceId == 0) return;
            if (h.IsAttached)
            {
                Wait();
                h.Api.instance_destroy(h.Context, new AgesCustomInstance { id = character.InstanceId });
                s_Instances.Remove(character);
            }
            character.InstanceId = 0;
        }

        static void OnBuildsLost()
        {
            var again = s_Active;
            EndBuild(false);
            if (again != null) again.MarkDirty();
        }

        static void OnUnloaded()
        {
            EndBuild(false);
            foreach (var c in s_Instances)
                if (c != null) c.InstanceId = 0;
            s_Instances.Clear();
        }

        /// <summary>Instance synced with the component's model, state and values.</summary>
        static AgesCustomBuild CreateBuild(CustomCharacter c)
        {
            if (c.Model == null) throw new InvalidOperationException("no model");
            if (!c.Model.IsCooked) throw new InvalidOperationException($"{c.Model.name} did not compile");
            if (!CustomLibrary.TryOpen(out string error)) throw new InvalidOperationException(error);
            Wait();
            var h = CustomLibrary.Handle;
            ulong model = CustomLibrary.Register(c.Model.Data);

            var instance = new AgesCustomInstance { id = c.InstanceId };
            if (instance.id == 0)
            {
                var desc = new AgesCustomInstanceDesc
                {
                    size = (uint)sizeof(AgesCustomInstanceDesc), version = AgesCustomH.AGES_CUSTOM_INSTANCE_DESC_VERSION,
                    model = model,
                };
                AgesCore.Check(h.Api.instance_create(h.Context, &desc, &instance), "ages_custom instance_create");
                c.InstanceId = instance.id;
                s_Instances.Add(c);
            }

            AgesCore.Check(h.Api.instance_reset(h.Context, instance), "ages_custom instance_reset");
            if (c.State > 0 && c.State < c.Model.States.Count)
                AgesCore.Check(h.Api.instance_set_state(h.Context, instance, (uint)c.State), "ages_custom instance_set_state");
            foreach (var v in c.Values)
            {
                int p = c.Model.IndexOfParameter(v.name);
                if (p < 0) continue; // the model no longer has it
                var value = new AgesCustomValue { type = c.Model.Parameters[p].type, i = v.i };
                value.f[0] = v.v.x; value.f[1] = v.v.y; value.f[2] = v.v.z; value.f[3] = v.v.w;
                AgesCore.Check(h.Api.param_set(h.Context, instance, (uint)p, &value), "ages_custom param_set");
            }

            var bd = new AgesCustomBuildDesc
            {
                size = (uint)sizeof(AgesCustomBuildDesc), version = AgesCustomH.AGES_CUSTOM_BUILD_DESC_VERSION,
                lod_first = (uint)c.FirstLod, mips_to_skip = (uint)c.MipsToSkip,
            };
            AgesCustomBuild build;
            AgesCore.Check(h.Api.build_create(h.Context, instance, &bd, &build), "ages_custom build_create");
            return build;
        }

        static void Schedule(float budgetMs)
        {
            var job = new StepJob
            {
                build = s_Build, budgetNs = (ulong)(Mathf.Max(0f, budgetMs) * 1e6f),
                result = s_Result, status = s_Status,
            };
            s_Job = job.Schedule();
            CustomLibrary.Handle.AddDependency(s_Job);
            JobHandle.ScheduleBatchedJobs();
        }

        static void Start(CustomCharacter c)
        {
            c.TakeDirty();
            try
            {
                s_Build = CreateBuild(c);
            }
            catch (Exception e)
            {
                c.Status = e.Message;
                return;
            }
            s_Active = c;
            s_Result = new NativeReference<int>(Allocator.Persistent);
            s_Status = new NativeReference<AgesCustomBuildStatus>(new AgesCustomBuildStatus
            {
                size = (uint)sizeof(AgesCustomBuildStatus), version = AgesCustomH.AGES_CUSTOM_BUILD_STATUS_VERSION,
            }, Allocator.Persistent);
        }

        /// <summary>Applies the finished active build, or records why it failed.</summary>
        static void Finish(int result)
        {
            var c = s_Active;
            Wait();
            try
            {
                AgesHost.DrainLog();
                AgesCore.Check(result, "ages_custom build_step");
                c.LastBuildMilliseconds = s_Status.Value.time_ns / 1e6;
                c.Apply(s_Build);
                c.Status = "";
                c.RaiseBuilt();
            }
            catch (Exception e)
            {
                c.Status = e.Message;
                Debug.LogWarning($"[ages:custom] {c.name}: {e.Message}", c);
            }
            finally
            {
                EndBuild(CustomLibrary.Handle.IsAttached);
            }
        }

        /// <summary>One frame's work. Installed in the player loop and the editor update.</summary>
        public static void Pump()
        {
            if (s_Active != null)
            {
                if (!s_Job.IsCompleted) return;
                s_Job.Complete();
                int result = s_Result.Value;
                if (result == AgesCustomH.AGES_CUSTOM_PENDING) Schedule(BudgetMilliseconds);
                else Finish(result);
                return;
            }
            while (s_Queue.Count > 0)
            {
                var next = s_Queue[0];
                s_Queue.RemoveAt(0);
                if (next == null || !next.Dirty || !next.isActiveAndEnabled) continue;
                Start(next);
                if (s_Active == null) continue;
                Schedule(BudgetMilliseconds);
                return;
            }
        }

        internal static bool BuildNow(CustomCharacter c)
        {
            Subscribe();
            if (s_Active != null) // finish or drop the one in progress first
            {
                var other = s_Active;
                EndBuild(CustomLibrary.Handle.IsAttached);
                if (other != c) other.MarkDirty();
            }
            s_Queue.Remove(c);
            Start(c);
            if (s_Active == null) return false;
            Schedule(0f);
            s_Job.Complete();
            Finish(s_Result.Value);
            return c.Status.Length == 0;
        }

        static void ReleaseAll()
        {
            if (!CustomLibrary.Handle.IsAttached) return;
            EndBuild(true);
            foreach (var c in new List<CustomCharacter>(s_Instances))
                if (c != null) ReleaseInstance(c);
        }

        struct CustomPump { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(PreLateUpdate)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList ?? Array.Empty<PlayerLoopSystem>());
                if (list.Exists(s => s.type == typeof(CustomPump))) return;
                list.Add(new PlayerLoopSystem { type = typeof(CustomPump), updateDelegate = PumpInPlay });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void PumpInPlay()
        {
            if (Application.isPlaying) Pump();
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor()
        {
            UnityEditor.EditorApplication.update += () =>
            {
                if (!Application.isPlaying) Pump();
            };
            // Instances live in the library, which outlives the scripting domain.
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += ReleaseAll;
        }
#endif
    }
}
