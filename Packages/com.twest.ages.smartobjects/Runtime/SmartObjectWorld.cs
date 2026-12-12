// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>
    /// Owns one native smart-object world and its tag table. Create() is explicit so
    /// that tools and tests can use it in Edit Mode; in Play Mode it runs on enable.
    /// The world survives a script reload and is destroyed with this component.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    [AddComponentMenu("AGES/Smart Objects/Smart Object World")]
    [Icon("Packages/com.twest.ages.smartobjects/Editor/Icons/SmartObjectWorld.png")]
    public sealed unsafe class SmartObjectWorld : MonoBehaviour
    {
        [Tooltip("Tag registry that maps tag names to ids for this world.")]
        public TagRegistry tagRegistry;
        [Min(0.1f)] public float cellSize = 4f;

        // Not [SerializeField]: survives a script reload, but is never saved to the scene.
        ulong _world;
        readonly List<SmartObject> _objects = new List<SmartObject>();
        NativeArray<AgesSobjObject> _moved;
        NativeArray<AgesTransform> _poses;

        static readonly List<SmartObjectWorld> s_Live = new List<SmartObjectWorld>();
        /// <summary>Components that own a world right now; what the debugger lists.</summary>
        public static IReadOnlyList<SmartObjectWorld> Live => s_Live;
        public IReadOnlyList<SmartObject> Objects => _objects;

        public bool IsCreated => _world != 0;
        public AgesSobjWorld Handle => new AgesSobjWorld { id = _world };
        static SystemHandle<AgesSobjApi> System => Sobj.Handle;

        public void Create()
        {
            Sobj.Open();
            if (IsCreated) return;
            var desc = new AgesSobjWorldDesc
            {
                size = (uint)sizeof(AgesSobjWorldDesc),
                version = AgesSobjH.AGES_SOBJ_WORLD_DESC_VERSION,
                cell_size = cellSize,
            };
            System.Complete();
            AgesSobjWorld world;
            AgesCore.Check(System.Api.world_create(System.Context, &desc, &world), "world_create");
            _world = world.id;
            s_Live.Add(this);
            if (tagRegistry != null) DefineTags(tagRegistry.Definitions());
        }

        public void DefineTags(AgesSobjTagDef[] defs)
        {
            if (defs.Length == 0) return;
            System.Complete();
            fixed (AgesSobjTagDef* p = defs)
                AgesCore.Check(System.Api.tags_define(System.Context, Handle, p, (uint)defs.Length), "tags_define");
        }

        public void DestroyWorld()
        {
            s_Live.Remove(this);
            if (!IsCreated || !System.IsAttached) { _world = 0; return; }
            System.Complete();
            System.Api.world_destroy(System.Context, Handle);
            _world = 0;
        }

        // A script reload empties the static list; the world itself is still there.
        void OnEnable()
        {
            if (IsCreated && !s_Live.Contains(this)) s_Live.Add(this);
        }

        // Start, not OnEnable: a script that adds this component can still set the fields.
        void Start()
        {
            if (Application.isPlaying) Create();
        }

        void LateUpdate() => FlushTransforms();

        void OnDestroy()
        {
            DestroyWorld();
            if (_moved.IsCreated) _moved.Dispose();
            if (_poses.IsCreated) _poses.Dispose();
        }

        /// <summary>Releases native arrays without destroying the library's world.</summary>
        public void ReleaseManaged()
        {
            s_Live.Remove(this);
            if (_moved.IsCreated) _moved.Dispose();
            if (_poses.IsCreated) _poses.Dispose();
            _world = 0;
        }

        internal void Track(SmartObject o) => _objects.Add(o);
        internal void Untrack(SmartObject o) => _objects.Remove(o);

        /// <summary>Pushes the transforms of every object that moved, in one call.</summary>
        public int FlushTransforms()
        {
            if (!IsCreated) return 0;
            AgesCore.Reserve(ref _moved, _objects.Count);
            AgesCore.Reserve(ref _poses, _objects.Count);
            int n = 0;
            foreach (var o in _objects)
            {
                var t = o.transform;
                if (!t.hasChanged) continue;
                t.hasChanged = false;
                _moved[n] = o.Handle;
                _poses[n] = Sobj.Pose(t.position, t.rotation);
                n++;
            }
            if (n == 0) return 0;
            System.Complete();
            AgesCore.Check(System.Api.objects_set_transforms(System.Context, Handle,
                (AgesSobjObject*)_moved.GetUnsafePtr(), (AgesTransform*)_poses.GetUnsafePtr(), (uint)n), "objects_set_transforms");
            return n;
        }

        public AgesSobjObject CreateObject(ulong templateId, Vector3 position, Quaternion rotation, uint[] tags, ulong user)
        {
            System.Complete();
            var pose = Sobj.Pose(position, rotation);
            var t = Sobj.Tags(tags);
            AgesSobjObject obj;
            AgesCore.Check(System.Api.object_create(System.Context, Handle, templateId, &pose, &t, user, &obj), "object_create");
            return obj;
        }

        public void DestroyObject(AgesSobjObject obj)
        {
            System.Complete();
            AgesCore.Check(System.Api.object_destroy(System.Context, Handle, obj), "object_destroy");
        }

        public void SetObjectEnabled(AgesSobjObject obj, bool enabled)
        {
            System.Complete();
            AgesCore.Check(System.Api.object_set_enabled(System.Context, Handle, obj, enabled ? 1u : 0u), "object_set_enabled");
        }

        /// <summary>Schedules the query batch as a Burst job on the system's dependency.</summary>
        public JobHandle ScheduleQueries(NativeArray<AgesSobjQuery> queries, int count, NativeArray<AgesSobjQueryResult> results,
                                         NativeArray<uint> counts, int capacity, NativeArray<int> status, int batchSize = 32)
        {
            var job = new SobjQueryJob
            {
                World = Handle, Count = count, BatchSize = batchSize, Capacity = capacity,
                Queries = queries, Results = results, Counts = counts, Status = status,
            };
            var handle = job.Schedule(SobjQueryJob.Batches(count, batchSize), 1);
            System.AddDependency(handle);
            return handle;
        }

        /// <summary>Requests are applied in array order; the first for a slot wins.</summary>
        public void ClaimBatch(NativeArray<AgesSobjClaimRequest> requests, int count, NativeArray<AgesSobjClaimResult> results)
        {
            if (count == 0) return;
            System.Complete();
            AgesCore.Check(System.Api.claim_batch(System.Context, Handle, (AgesSobjClaimRequest*)requests.GetUnsafePtr(),
                (uint)count, (AgesSobjClaimResult*)results.GetUnsafePtr()), "claim_batch");
        }

        /// <summary>CLAIMED to IN_USE. False if the claim is gone.</summary>
        public bool Use(AgesSobjClaim claim)
        {
            System.Complete();
            return System.Api.use(System.Context, Handle, claim) >= 0;
        }

        public bool Release(AgesSobjClaim claim)
        {
            System.Complete();
            return System.Api.release(System.Context, Handle, claim) >= 0;
        }

        public bool TryGetSlot(AgesSobjObject obj, uint slot, out AgesSobjSlotInfo info)
        {
            var i = new AgesSobjSlotInfo { size = (uint)sizeof(AgesSobjSlotInfo), version = AgesSobjH.AGES_SOBJ_SLOT_INFO_VERSION };
            int r = System.Api.slot_get(System.Context, Handle, obj, slot, &i);
            info = i;
            return r >= 0;
        }

        /// <summary>Moves the oldest events into `buffer`; call again while it comes back full.</summary>
        public int DrainEvents(NativeArray<AgesSobjEvent> buffer)
        {
            System.Complete();
            uint n;
            AgesCore.Check(System.Api.events_drain(System.Context, Handle, (AgesSobjEvent*)buffer.GetUnsafePtr(),
                (uint)buffer.Length, &n), "events_drain");
            return (int)n;
        }
    }
}
