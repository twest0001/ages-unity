// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Runs the frame order of ages_camera.h once per frame, at the start of
// PostLateUpdate: after animation, character movement and LateUpdate scripts.
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Cameras
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesCameraWorld
    {
        static readonly List<AgesCameraBrain> s_Brains = new List<AgesCameraBrain>();
        static readonly List<AgesCameraSubject> s_Subjects = new List<AgesCameraSubject>();
        static readonly List<AgesCameraShakeEmitter> s_Emitters = new List<AgesCameraShakeEmitter>();
        static readonly Dictionary<ulong, AgesCameraSet> s_Sets = new Dictionary<ulong, AgesCameraSet>();
        static readonly Dictionary<ulong, Transform> s_Owners = new Dictionary<ulong, Transform>();
        static readonly List<AgesCameraVariableWrite> s_Writes = new List<AgesCameraVariableWrite>();
        static CameraCollision s_NextFrame, s_SameFrame;
        static NativeArray<AgesCameraFrameView> s_Views;
        static NativeArray<AgesCameraPose> s_Poses;
        static NativeArray<AgesCameraEvent> s_Events;
        static NativeArray<AgesCameraContextInput> s_Inputs;
        static uint s_Generation;
        static bool s_Hooked;

        static SystemHandle<AgesCameraApi> Handle => CameraSystem.Handle;

        public static IReadOnlyList<AgesCameraBrain> Brains => s_Brains;

        struct AgesCameraStep { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(PostLateUpdate)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == typeof(AgesCameraStep))) return;
                list.Insert(0, new PlayerLoopSystem { type = typeof(AgesCameraStep), updateDelegate = Tick });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void* Ctx
        {
            get { Handle.Open(); Hook(); return Handle.Context; }
        }

        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            s_Generation = Handle.Generation;
            Handle.Closed += Forget;
            AgesCameraSet.Changed += set => { if (Handle.IsAttached && s_Sets.ContainsKey(set.AssetId)) Register(set); };
            Application.quitting += Release;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
#endif
        }

        static void Forget() // the library was closed: every id it gave out is gone
        {
            s_Sets.Clear();
            s_Owners.Clear();
            foreach (var b in s_Brains) b.View = default;
            foreach (var s in s_Subjects) s.Context = default;
            foreach (var e in s_Emitters) e.Source = default;
        }

        static void Release()
        {
            s_NextFrame?.Dispose(); s_NextFrame = null;
            s_SameFrame?.Dispose(); s_SameFrame = null;
            if (s_Views.IsCreated) s_Views.Dispose();
            if (s_Poses.IsCreated) s_Poses.Dispose();
            if (s_Events.IsCreated) s_Events.Dispose();
            if (s_Inputs.IsCreated) s_Inputs.Dispose();
        }

        static void Register(AgesCameraSet set)
        {
            var blob = set.Cook();
            void* ctx = Ctx;
            fixed (byte* p = blob)
                AgesCore.Check(Handle.Api.asset_register(ctx, set.AssetId, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 }),
                               $"asset_register({set.name})");
            s_Sets[set.AssetId] = set;
        }

        static void EnsureSet(AgesCameraSet set)
        {
            if (!s_Sets.ContainsKey(set.AssetId)) Register(set);
        }

        static AgesCameraView EnsureView(AgesCameraBrain brain)
        {
            if (brain.View.id != 0) return brain.View;
            void* ctx = Ctx;
            var desc = new AgesCameraViewDesc
            {
                size = (uint)sizeof(AgesCameraViewDesc), version = AgesCameraH.AGES_CAMERA_VIEW_DESC_VERSION,
                aspect = Mathf.Max(brain.Camera.aspect, 1e-3f), seed = brain.seed,
            };
            AgesCameraView view;
            AgesCore.Check(Handle.Api.view_create(ctx, &desc, &view), "view_create");
            return brain.View = view;
        }

        static bool EnsureContext(AgesCameraSubject subject)
        {
            if (subject.Context.id != 0) return true;
            if (!subject.brain || !subject.set || !subject.brain.isActiveAndEnabled) return false;
            EnsureSet(subject.set);
            var desc = new AgesCameraContextDesc
            {
                size = (uint)sizeof(AgesCameraContextDesc), version = AgesCameraH.AGES_CAMERA_CONTEXT_DESC_VERSION,
                asset_id = subject.set.AssetId, view = EnsureView(subject.brain), priority = subject.priority,
            };
            AgesCameraContext context;
            AgesCore.Check(Handle.Api.context_create(Ctx, &desc, &context), "context_create");
            subject.Context = context;
            s_Owners[context.id] = subject.transform;
            return true;
        }

        internal static void Add(AgesCameraBrain b) { if (!s_Brains.Contains(b)) s_Brains.Add(b); }
        internal static void Add(AgesCameraSubject s) { if (!s_Subjects.Contains(s)) s_Subjects.Add(s); }
        internal static void Add(AgesCameraShakeEmitter e) { if (!s_Emitters.Contains(e)) s_Emitters.Add(e); }

        internal static void Remove(AgesCameraBrain brain)
        {
            s_Brains.Remove(brain);
            if (brain.View.id == 0 || !Handle.IsAttached) return;
            ulong dead = brain.View.id;
            s_Writes.RemoveAll(w => w.view.id == dead);
            Handle.Complete();
            Handle.Api.view_destroy(Handle.Context, brain.View); // also destroys its contexts
            brain.View = default;
            foreach (var s in s_Subjects)
                if (s.brain == brain) { s_Owners.Remove(s.Context.id); s.Context = default; }
        }

        internal static void Remove(AgesCameraSubject subject)
        {
            s_Subjects.Remove(subject);
            if (subject.Context.id == 0 || !Handle.IsAttached) return;
            ulong gone = subject.Context.id;
            s_Writes.RemoveAll(w => w.context.id == gone);
            Handle.Complete();
            Handle.Api.context_destroy(Handle.Context, subject.Context);
            s_Owners.Remove(subject.Context.id);
            subject.Context = default;
        }

        internal static void Remove(AgesCameraShakeEmitter e)
        {
            s_Emitters.Remove(e);
            if (e.Source.id == 0 || !Handle.IsAttached) return;
            Handle.Complete();
            Handle.Api.source_destroy(Handle.Context, e.Source);
            e.Source = default;
        }

        internal static void Write(AgesCameraBrain brain, AgesCameraSubject subject, string name, int type, Vector4 value)
        {
            if (!Application.isPlaying) return;
            var w = new AgesCameraVariableWrite { view = EnsureView(brain), variable = AgesCore.NameId(name), type = type };
            if (subject && EnsureContext(subject)) w.context = subject.Context;
            w.value[0] = value.x; w.value[1] = value.y; w.value[2] = value.z; w.value[3] = value.w;
            s_Writes.Add(w);
        }

        internal static void ActivateRig(AgesCameraBrain brain, AgesCameraSubject subject, string rig)
        {
            if (!subject || !EnsureContext(subject)) return;
            AgesCore.Check(Handle.Api.view_activate_rig(Ctx, EnsureView(brain), subject.Context, AgesCore.NameId(rig)), "view_activate_rig");
        }

        internal static void DeactivateRig(AgesCameraBrain brain) =>
            AgesCore.Check(Handle.Api.view_deactivate_rig(Ctx, EnsureView(brain)), "view_deactivate_rig");

        internal static void SetControlRotation(AgesCameraBrain brain, Vector3 radians)
        {
            var v = new AgesVec3 { x = radians.x, y = radians.y, z = radians.z };
            AgesCore.Check(Handle.Api.view_set_control_rotation(Ctx, EnsureView(brain), &v), "view_set_control_rotation");
        }

        internal static AgesCameraShake StartShake(AgesCameraBrain brain, AgesCameraSet set, string shake, float scale)
        {
            EnsureSet(set);
            var p = new AgesCameraShakeParams
            {
                size = (uint)sizeof(AgesCameraShakeParams), version = AgesCameraH.AGES_CAMERA_SHAKE_PARAMS_VERSION,
                asset_id = set.AssetId, shake = AgesCore.NameId(shake), scale = scale, play_space = -1,
            };
            AgesCameraShake handle;
            AgesCore.Check(Handle.Api.shake_start(Ctx, EnsureView(brain), &p, &handle), "shake_start");
            return handle;
        }

        internal static void StopShake(AgesCameraShake shake, bool immediately)
        {
            if (shake.id != 0 && Handle.IsAttached) Handle.Api.shake_stop(Handle.Context, shake, immediately ? 1u : 0u);
        }

        [BurstCompile]
        struct EvaluateJob : IJobParallelFor
        {
            public void Execute(int i)
            {
                ref var slot = ref CameraShared.Slot.Data;
                slot.api.evaluate_range(slot.ctx, (uint)i, (uint)i + 1);
            }
        }

        [BurstCompile]
        struct ResolveJob : IJobParallelFor
        {
            public void Execute(int i)
            {
                ref var slot = ref CameraShared.Slot.Data;
                slot.api.resolve_range(slot.ctx, (uint)i, (uint)i + 1);
            }
        }

        static void Submit(CameraCollision collision)
        {
            var results = collision.Collect(s_Owners, out int count);
            if (count > 0)
                AgesCore.Check(Handle.Api.queries_submit(Handle.Context, (AgesCameraQueryResult*)results.GetUnsafeReadOnlyPtr(), (uint)count),
                               "queries_submit");
        }

        static int Read(CameraCollision collision, uint flags, int views)
        {
            var queries = collision.Queries(views * (int)AgesCameraH.AGES_CAMERA_MAX_QUERIES);
            uint count;
            AgesCore.Check(Handle.Api.queries_read(Handle.Context, flags, (AgesCameraQuery*)queries.GetUnsafePtr(), (uint)queries.Length, &count),
                           "queries_read");
            return (int)count;
        }

        static void Tick()
        {
            if (!Application.isPlaying || s_Brains.Count == 0) return;
            void* ctx = Ctx;
            Handle.Complete();
            if (Handle.Generation != s_Generation) // hot-swapped: state came across, sets are registered again
            {
                s_Generation = Handle.Generation;
                foreach (var set in new List<AgesCameraSet>(s_Sets.Values)) Register(set);
            }
            s_NextFrame ??= new CameraCollision();
            s_SameFrame ??= new CameraCollision();
            float dt = Mathf.Max(0f, Time.deltaTime);

            Submit(s_NextFrame);

            AgesCore.Reserve(ref s_Inputs, s_Subjects.Count);
            int inputs = 0;
            foreach (var subject in s_Subjects)
            {
                if (!EnsureContext(subject)) continue;
                s_Inputs[inputs++] = subject.BuildInput(dt);
                int n = Math.Min(subject.targets.Count, (int)AgesCameraH.AGES_CAMERA_MAX_TARGETS);
                var targets = stackalloc AgesCameraTarget[(int)AgesCameraH.AGES_CAMERA_MAX_TARGETS];
                int used = 0;
                for (int i = 0; i < n; i++)
                {
                    var t = subject.targets[i];
                    if (!t.transform) continue;
                    var p = t.transform.position;
                    targets[used++] = new AgesCameraTarget { position = new AgesVec3 { x = p.x, y = p.y, z = p.z }, radius = t.radius, weight = t.weight };
                }
                AgesCore.Check(Handle.Api.context_set_targets(ctx, subject.Context, targets, (uint)used), "context_set_targets");
            }
            if (inputs > 0)
                AgesCore.Check(Handle.Api.contexts_update(ctx, (AgesCameraContextInput*)s_Inputs.GetUnsafeReadOnlyPtr(), (uint)inputs), "contexts_update");

            foreach (var brain in s_Brains) EnsureView(brain);

            if (s_Writes.Count > 0)
            {
                var writes = s_Writes.ToArray();
                fixed (AgesCameraVariableWrite* p = writes)
                    AgesCore.Check(Handle.Api.variables_write(ctx, p, (uint)writes.Length), "variables_write");
                s_Writes.Clear();
            }

            foreach (var e in s_Emitters) UpdateEmitter(e);

            int views = s_Brains.Count;
            AgesCore.Reserve(ref s_Views, views);
            AgesCore.Reserve(ref s_Poses, views);
            AgesCore.Reserve(ref s_Events, views * (int)AgesCameraH.AGES_CAMERA_MAX_EVENTS);
            for (int i = 0; i < views; i++)
            {
                var b = s_Brains[i];
                s_Views[i] = new AgesCameraFrameView
                {
                    view = b.View, aspect = Mathf.Max(b.Camera.aspect, 1e-3f),
                    flags = b.CutPending ? AgesCameraH.AGES_CAMERA_VIEW_CUT : 0u,
                };
                b.CutPending = false;
            }

            AgesCore.Check(Handle.Api.frame_begin(ctx, dt, (AgesCameraFrameView*)s_Views.GetUnsafeReadOnlyPtr(), (uint)views), "frame_begin");
            var evaluate = new EvaluateJob().Schedule(views, 1);
            Handle.AddDependency(evaluate);
            Handle.Complete();

            int same = Read(s_SameFrame, AgesCameraH.AGES_CAMERA_QUERY_SAME_FRAME, views);
            s_SameFrame.Schedule(same);
            Submit(s_SameFrame);

            var resolve = new ResolveJob().Schedule(views, 1);
            Handle.AddDependency(resolve);
            Handle.Complete();

            uint events;
            AgesCore.Check(Handle.Api.frame_end(ctx, (AgesCameraPose*)s_Poses.GetUnsafePtr(), (uint)views,
                                                (AgesCameraEvent*)s_Events.GetUnsafePtr(), (uint)s_Events.Length, &events), "frame_end");

            s_NextFrame.Schedule(Read(s_NextFrame, AgesCameraH.AGES_CAMERA_QUERY_NEXT_FRAME, views));

            // Handlers may add or remove brains, so poses go out before events.
            var brains = s_Brains.ToArray();
            for (int i = 0; i < views; i++) brains[i].Apply(s_Poses[i]);
            for (int i = 0; i < (int)events; i++)
            {
                var e = s_Events[i];
                foreach (var b in brains)
                    if (b && b.View.id == e.view.id) b.RaiseEvent(e);
            }
        }

        static void UpdateEmitter(AgesCameraShakeEmitter e)
        {
            if (!e.set) return;
            var p = e.transform.position;
            var position = new AgesVec3 { x = p.x, y = p.y, z = p.z };
            if (e.Source.id == 0)
            {
                EnsureSet(e.set);
                var desc = new AgesCameraSourceDesc
                {
                    size = (uint)sizeof(AgesCameraSourceDesc), version = AgesCameraH.AGES_CAMERA_SOURCE_DESC_VERSION,
                    asset_id = e.set.AssetId, shake = AgesCore.NameId(e.shake), inner_radius = e.innerRadius, outer_radius = e.outerRadius,
                    attenuation = e.quadraticFalloff ? AgesCameraH.AGES_CAMERA_ATTENUATION_QUADRATIC : AgesCameraH.AGES_CAMERA_ATTENUATION_LINEAR,
                    position = position, scale = e.scale,
                };
                AgesCameraSource source;
                AgesCore.Check(Handle.Api.source_create(Handle.Context, &desc, &source), "source_create");
                e.Source = source;
                return;
            }
            var update = new AgesCameraSourceUpdate { source = e.Source, position = position, scale = e.scale };
            AgesCore.Check(Handle.Api.sources_update(Handle.Context, &update, 1), "sources_update");
        }
    }
}
