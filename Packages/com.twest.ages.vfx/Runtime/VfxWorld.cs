// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Vfx
{
    /// <summary>The one ages_vfx world of the Unity session: instances in, draw batches out.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class VfxWorld
    {
        static readonly List<VfxInstance> s_Instances = new List<VfxInstance>();
        static AgesVfxWorld s_World;
        static VfxRunner s_Runner;
        static VfxDraw s_Draw;
        static NativeArray<AgesVfxBatch> s_Batches;
        static NativeArray<AgesVfxSpawnGroup> s_Groups;
        static NativeArray<AgesVfxBatchConstants> s_Constants;
        static NativeArray<AgesVfxInstanceUpdate> s_Updates;
        static int s_LastFrame = -1;
        static float s_LastTime;

        public static AgesVfxFrameStats LastStats { get; private set; }
        public static IReadOnlyList<VfxInstance> Instances => s_Instances;

        public static void Add(VfxInstance instance)
        {
            if (!s_Instances.Contains(instance)) s_Instances.Add(instance);
            EnsureRunner();
        }

        public static void Remove(VfxInstance instance)
        {
            Destroy(instance);
            s_Instances.Remove(instance);
        }

        public static void Command(VfxInstance instance, uint command)
        {
            var handle = VfxSystem.Handle;
            if (s_World.id == 0 || instance.handle.id == 0 || !handle.IsAttached)
            {
                instance.pending = command; // sent once the next Tick has created it
                return;
            }
            AgesCore.Check(handle.Api.instance_play(handle.Context, s_World, instance.handle, command), "instance_play");
        }

        static void EnsureRunner()
        {
            if (s_Runner != null) return;
            var go = new GameObject("AGES VFX") { hideFlags = HideFlags.HideAndDontSave };
            s_Runner = go.AddComponent<VfxRunner>();
        }

        static void Destroy(VfxInstance instance)
        {
            var handle = VfxSystem.Handle;
            if (s_World.id != 0 && instance.handle.id != 0 && handle.IsAttached)
                handle.Api.instance_destroy(handle.Context, s_World, instance.handle);
            instance.handle = default;
            instance.created = null;
        }

        /// <summary>Seconds per tick for offline rendering; null follows the clock.</summary>
        public static float? FixedDeltaTime { get; set; }

        static float DeltaTime()
        {
            if (FixedDeltaTime.HasValue) return FixedDeltaTime.Value;
            float now = Application.isPlaying ? Time.time : Time.realtimeSinceStartup;
            float dt = Application.isPlaying ? Time.deltaTime : now - s_LastTime;
            s_LastTime = now;
            return Mathf.Clamp(dt, 0f, 0.1f);
        }

        static AgesTransform ToAges(Transform t)
        {
            Vector3 p = t.position, s = t.lossyScale;
            Quaternion r = t.rotation;
            return new AgesTransform
            {
                rot = new AgesQuat { x = r.x, y = r.y, z = r.z, w = r.w },
                pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
            };
        }

        static void Create(VfxInstance instance, SystemHandle<AgesVfxApi> handle)
        {
            var registered = VfxEffects.Register(instance.effect);
            if (registered == null) return;
            var d = new AgesVfxInstanceDesc
            {
                size = (uint)sizeof(AgesVfxInstanceDesc),
                version = AgesVfxH.AGES_VFX_INSTANCE_DESC_VERSION,
                effect_id = registered.id,
                seed = (uint)instance.seed,
                transform = ToAges(instance.transform),
                flags = instance.playOnEnable ? 0u : AgesVfxH.AGES_VFX_INSTANCE_PAUSED,
            };
            d.wind[0] = instance.wind.x;
            d.wind[1] = instance.wind.y;
            d.wind[2] = instance.wind.z;
            AgesVfxInstance created;
            int r = handle.Api.instance_create(handle.Context, s_World, &d, &created);
            if (r < 0)
            {
                Debug.LogError($"[ages:vfx] instance_create: {AgesCore.ResultName(r)}", instance);
                return;
            }
            instance.handle = created;
            instance.created = instance.effect;
            if (instance.pending is uint command)
            {
                instance.pending = null;
                Command(instance, command);
            }
        }

        public static void Tick()
        {
            if (Application.isPlaying)
            {
                if (s_LastFrame == Time.frameCount) return;
                s_LastFrame = Time.frameCount;
            }
            if (s_Instances.Count == 0 || !VfxSystem.TryOpen()) return;
            var handle = VfxSystem.Handle;
            if (s_World.id == 0)
            {
                var wd = new AgesVfxWorldDesc
                {
                    size = (uint)sizeof(AgesVfxWorldDesc),
                    version = AgesVfxH.AGES_VFX_WORLD_DESC_VERSION,
                };
                AgesVfxWorld world;
                AgesCore.Check(handle.Api.world_create(handle.Context, &wd, &world), "world_create");
                s_World = world;
            }

            AgesCore.Reserve(ref s_Updates, s_Instances.Count);
            uint updates = 0;
            foreach (var instance in s_Instances)
            {
                if (instance.created != instance.effect) Destroy(instance);
                if (instance.effect == null) continue;
                if (instance.handle.id == 0) Create(instance, handle);
                if (instance.handle.id == 0) continue;
                var u = new AgesVfxInstanceUpdate
                {
                    instance = instance.handle,
                    transform = ToAges(instance.transform),
                    mask = AgesVfxH.AGES_VFX_UPDATE_TRANSFORM | AgesVfxH.AGES_VFX_UPDATE_WIND,
                };
                u.wind[0] = instance.wind.x;
                u.wind[1] = instance.wind.y;
                u.wind[2] = instance.wind.z;
                s_Updates[(int)updates++] = u;
            }
            AgesCore.Check(handle.Api.instances_update(handle.Context, s_World,
                (AgesVfxInstanceUpdate*)s_Updates.GetUnsafeReadOnlyPtr(), updates), "instances_update");

            var input = new AgesVfxFrameInput
            {
                size = (uint)sizeof(AgesVfxFrameInput),
                version = AgesVfxH.AGES_VFX_FRAME_INPUT_VERSION,
                delta_time = DeltaTime(),
                frame_index = (uint)Time.frameCount,
            };
            var stats = new AgesVfxFrameStats
            {
                size = (uint)sizeof(AgesVfxFrameStats),
                version = AgesVfxH.AGES_VFX_FRAME_STATS_VERSION,
            };
            AgesCore.Check(handle.Api.world_step(handle.Context, s_World, &input, &stats), "world_step");
            LastStats = stats;
#if UNITY_EDITOR
            // Keep Edit Mode previews moving, including through a wait before the first burst.
            if (!Application.isPlaying) UnityEditor.EditorApplication.QueuePlayerLoopUpdate();
#endif
            if (stats.batch_count == 0) return;

            AgesCore.Reserve(ref s_Batches, (int)stats.batch_count);
            AgesCore.Reserve(ref s_Groups, (int)stats.group_count);
            AgesCore.Reserve(ref s_Constants, (int)stats.batch_count);
            AgesView batches = AgesCore.View(s_Batches), groups = AgesCore.View(s_Groups), constants = AgesCore.View(s_Constants);
            AgesCore.Check(handle.Api.world_batches(handle.Context, s_World, &batches, &groups, &constants), "world_batches");

            s_Draw ??= new VfxDraw();
            s_Draw.Submit(s_World,
                s_Batches.GetSubArray(0, (int)stats.batch_count),
                s_Groups.GetSubArray(0, (int)stats.group_count),
                s_Constants.GetSubArray(0, (int)stats.batch_count),
                (int)stats.slot_count);
        }

        /// <summary>Destroys the world, registrations and buffers. Components recreate them.</summary>
        public static void Shutdown()
        {
            foreach (var instance in s_Instances) { instance.handle = default; instance.created = null; }
            var handle = VfxSystem.Handle;
            if (s_World.id != 0 && handle.IsAttached) handle.Api.world_destroy(handle.Context, s_World);
            s_World = default;
            VfxEffects.Clear();
            // The runner is not saved and would outlive a domain reload, one more each time.
            if (s_Runner != null) Object.DestroyImmediate(s_Runner.gameObject);
            s_Runner = null;
            s_Draw?.Dispose();
            s_Draw = null;
            if (s_Batches.IsCreated) s_Batches.Dispose();
            if (s_Groups.IsCreated) s_Groups.Dispose();
            if (s_Constants.IsCreated) s_Constants.Dispose();
            if (s_Updates.IsCreated) s_Updates.Dispose();
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload() => UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Shutdown;
#else
        [RuntimeInitializeOnLoadMethod]
        static void HookQuit() => Application.quitting += Shutdown;
#endif
    }
}
