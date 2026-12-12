// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mirrors the enabled occluders into one ages_sdf scene.
// Hot-swap needs no re-registration: the library's state blob keeps meshes,
// instances and their ids.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Sdf
{
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(100)] // after scripts have moved things
    [AddComponentMenu("AGES/Distance Fields/Distance Field World")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.sdf/Editor/Icons/AgesSdfWorld.png")]
    public sealed unsafe class SdfWorld : MonoBehaviour
    {
        struct MeshEntry
        {
            public AgesSdfMesh handle;
            public int revision;
            public int users;
            public bool failed;
        }

        struct InstanceEntry
        {
            public AgesSdfInstance handle;
            public AgesSdfInstanceDesc desc;
            public SdfMeshAsset asset;
        }

        public static SdfWorld Active { get; private set; }

        [Tooltip("0 uses the library default.")]
        [SerializeField, Min(0)] int maxInstances;
        [Tooltip("Editor: every static mesh in the scene gets a baked distance field and an occluder by itself, and stays current as objects are added. Turn it off to place occluders by hand.")]
        [SerializeField] bool automaticOccluders;

        /// <summary>Editor only: keep an occluder on every static mesh. The editor adds and bakes them as objects appear.</summary>
        public bool AutomaticOccluders { get => automaticOccluders; set => automaticOccluders = value; }

        void Reset() => automaticOccluders = true; // new worlds start in automatic mode

        readonly Dictionary<SdfMeshAsset, MeshEntry> _meshes = new Dictionary<SdfMeshAsset, MeshEntry>();
        readonly Dictionary<SdfOccluder, InstanceEntry> _instances = new Dictionary<SdfOccluder, InstanceEntry>();
        readonly List<SdfOccluder> _gone = new List<SdfOccluder>();
        readonly List<SdfMeshAsset> _unused = new List<SdfMeshAsset>();
        readonly List<AgesSdfInstance> _destroy = new List<AgesSdfInstance>();
        readonly List<SdfOccluder> _create = new List<SdfOccluder>();
        readonly List<AgesSdfInstanceDesc> _createDescs = new List<AgesSdfInstanceDesc>();
        readonly List<AgesSdfInstance> _update = new List<AgesSdfInstance>();
        readonly List<AgesSdfInstanceDesc> _updateDescs = new List<AgesSdfInstanceDesc>();
        AgesSdfScene _scene;

        /// <summary>The native scene; id 0 until the first Sync.</summary>
        public AgesSdfScene Scene => _scene;
        public bool IsReady => _scene.id != 0 && SdfSystem.Handle.IsAttached;
        public int InstanceCount => _instances.Count;
        public int MeshCount => _meshes.Count;

        void OnEnable()
        {
            if (Active == null) Active = this;
            SdfSystem.Handle.Closed += Forget; // a closed library took the scene with it
        }

        void OnDisable()
        {
            DestroyScene();
            SdfSystem.Handle.Closed -= Forget;
            if (Active == this) Active = null;
        }

        void LateUpdate()
        {
            if (Active == this) Sync();
        }

        /// <summary>Applies occluder changes and commits them. Called each LateUpdate.</summary>
        public void Sync()
        {
            if (!SdfSystem.TryOpen()) return;
            var handle = SdfSystem.Handle;
            handle.Complete(); // MAIN calls: no query job may be running
            if (_scene.id == 0 && !CreateScene()) return;

            bool changed = Remove();
            changed |= CreateAndUpdate();
            changed |= ReleaseUnusedMeshes();
            if (changed)
                AgesCore.Check(handle.Api.scene_commit(handle.Context, _scene), "scene_commit");
        }

        bool CreateScene()
        {
            var handle = SdfSystem.Handle;
            var desc = new AgesSdfSceneDesc
            {
                size = (uint)sizeof(AgesSdfSceneDesc),
                version = AgesSdfH.AGES_SDF_SCENE_DESC_VERSION,
                max_instances = (uint)maxInstances,
            };
            AgesSdfScene scene;
            int r = handle.Api.scene_create(handle.Context, &desc, &scene);
            if (r != AgesAbiH.AGES_OK)
            {
                Debug.LogError($"[ages:sdf] scene_create failed: {AgesCore.ResultName(r)}", this);
                return false;
            }
            _scene = scene;
            return true;
        }

        void Forget()
        {
            _scene = default;
            _meshes.Clear();
            _instances.Clear();
        }

        void DestroyScene()
        {
            if (_scene.id != 0 && SdfSystem.Handle.IsAttached)
            {
                var handle = SdfSystem.Handle;
                handle.Complete();
                handle.Api.scene_destroy(handle.Context, _scene);
                foreach (var entry in _meshes.Values)
                    if (!entry.failed) SdfSystem.ReleaseMesh(entry.handle);
            }
            Forget();
        }

        static bool Wants(SdfOccluder o) => o != null && o.isActiveAndEnabled && o.Asset != null && o.Asset.HasData;

        bool Remove()
        {
            _gone.Clear();
            _destroy.Clear();
            foreach (var pair in _instances)
            {
                var o = pair.Key;
                var e = pair.Value;
                // A new asset or a rebake needs a new registration.
                if (Wants(o) && o.Asset == e.asset && _meshes.TryGetValue(e.asset, out var m) && m.revision == e.asset.Revision)
                    continue;
                _gone.Add(o);
                _destroy.Add(e.handle);
            }
            if (_gone.Count == 0) return false;
            var handle = SdfSystem.Handle;
            var ids = _destroy.ToArray();
            fixed (AgesSdfInstance* p = ids)
                AgesCore.Check(handle.Api.instances_destroy(handle.Context, _scene, p, (uint)ids.Length), "instances_destroy");
            foreach (var o in _gone)
            {
                var asset = _instances[o].asset;
                _instances.Remove(o);
                if (!ReferenceEquals(asset, null) && _meshes.TryGetValue(asset, out var m))
                {
                    --m.users;
                    _meshes[asset] = m;
                }
            }
            return true;
        }

        bool Register(SdfMeshAsset asset, out MeshEntry entry)
        {
            if (_meshes.TryGetValue(asset, out entry))
            {
                if (entry.revision == asset.Revision) return !entry.failed;
                if (!entry.failed) SdfSystem.ReleaseMesh(entry.handle);
                _meshes.Remove(asset);
            }
            entry = new MeshEntry { revision = asset.Revision };
            int r = SdfSystem.AcquireMesh(asset.Blob, out entry.handle);
            entry.failed = r != AgesAbiH.AGES_OK;
            if (entry.failed)
                Debug.LogError($"[ages:sdf] cannot register '{asset.name}': {AgesCore.ResultName(r)}. Rebake it.", asset);
            _meshes[asset] = entry;
            return !entry.failed;
        }

        static AgesSdfInstanceDesc Describe(SdfOccluder o, AgesSdfMesh mesh)
        {
            var t = o.transform;
            var p = t.position;
            var q = t.rotation;
            var s = t.lossyScale; // shear is not supported
            uint flags = o.isStatic ? AgesSdfH.AGES_SDF_INSTANCE_STATIC : 0u;
            if (!o.castShadow) flags |= AgesSdfH.AGES_SDF_INSTANCE_NO_SHADOW;
            if (!o.castAmbientOcclusion) flags |= AgesSdfH.AGES_SDF_INSTANCE_NO_AO;
            return new AgesSdfInstanceDesc
            {
                transform = new AgesTransform
                {
                    rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
                },
                mesh = mesh,
                flags = flags,
                self_shadow_bias = o.selfShadowBias,
                user_data = EntityId.ToULong(o.GetEntityId()),
            };
        }

        static bool Same(in AgesSdfInstanceDesc a, in AgesSdfInstanceDesc b)
        {
            var x = a;
            var y = b;
            byte* p = (byte*)&x, q = (byte*)&y;
            for (int i = 0; i < sizeof(AgesSdfInstanceDesc); ++i)
                if (p[i] != q[i]) return false;
            return true;
        }

        static bool Usable(in AgesSdfInstanceDesc d) =>
            math.abs(d.transform.scale.x) > 1e-6f && math.abs(d.transform.scale.y) > 1e-6f && math.abs(d.transform.scale.z) > 1e-6f;

        bool CreateAndUpdate()
        {
            _create.Clear();
            _createDescs.Clear();
            _update.Clear();
            _updateDescs.Clear();
            foreach (var o in SdfOccluder.All)
            {
                if (!Wants(o) || !Register(o.Asset, out var mesh)) continue;
                var desc = Describe(o, mesh.handle);
                if (!Usable(desc)) continue; // zero scale: left as it was
                if (_instances.TryGetValue(o, out var e))
                {
                    if (Same(e.desc, desc)) continue;
                    e.desc = desc;
                    _instances[o] = e;
                    _update.Add(e.handle);
                    _updateDescs.Add(desc);
                }
                else
                {
                    _create.Add(o);
                    _createDescs.Add(desc);
                }
            }

            var handle = SdfSystem.Handle;
            if (_update.Count > 0)
            {
                var ids = _update.ToArray();
                var descs = _updateDescs.ToArray();
                fixed (AgesSdfInstance* pi = ids)
                fixed (AgesSdfInstanceDesc* pd = descs)
                    AgesCore.Check(handle.Api.instances_update(handle.Context, _scene, pi, pd, (uint)ids.Length), "instances_update");
            }
            if (_create.Count > 0)
            {
                var descs = _createDescs.ToArray();
                var ids = new AgesSdfInstance[descs.Length];
                int r;
                fixed (AgesSdfInstanceDesc* pd = descs)
                fixed (AgesSdfInstance* pi = ids)
                    r = handle.Api.instances_create(handle.Context, _scene, pd, (uint)descs.Length, pi);
                if (r != AgesAbiH.AGES_OK)
                {
                    Debug.LogError($"[ages:sdf] instances_create({descs.Length}) failed: {AgesCore.ResultName(r)}", this);
                    return _update.Count > 0;
                }
                for (int i = 0; i < ids.Length; ++i)
                {
                    var asset = _create[i].Asset;
                    _instances[_create[i]] = new InstanceEntry { handle = ids[i], desc = descs[i], asset = asset };
                    var m = _meshes[asset];
                    ++m.users;
                    _meshes[asset] = m;
                }
            }
            return _update.Count > 0 || _create.Count > 0;
        }

        bool ReleaseUnusedMeshes()
        {
            _unused.Clear();
            foreach (var pair in _meshes)
                if (pair.Value.users <= 0) _unused.Add(pair.Key);
            bool released = false;
            foreach (var asset in _unused)
            {
                var entry = _meshes[asset];
                if (!entry.failed)
                {
                    SdfSystem.ReleaseMesh(entry.handle); // commits pending changes itself
                    released = true;
                }
                _meshes.Remove(asset);
            }
            return released;
        }

        // ---- queries (they see the scene as of the last Sync) ------------------

        /// <summary>Distance from a world point to the nearest occluder surface, negative inside.</summary>
        public bool TryDistance(Vector3 point, float maxDistance, out AgesSdfDistanceResult result)
        {
            result = default;
            if (!IsReady) return false;
            var handle = SdfSystem.Handle;
            var p = new AgesVec3 { x = point.x, y = point.y, z = point.z };
            AgesSdfDistanceResult r;
            if (handle.Api.query_distance(handle.Context, _scene, &p, maxDistance, &r, 0, 1) != AgesAbiH.AGES_OK) return false;
            result = r;
            return r.instance.id != 0;
        }

        /// <summary>Sphere trace; a radius above zero casts a sphere.</summary>
        public bool Raycast(Ray ray, float maxDistance, out AgesSdfRayHit hit, float radius = 0f)
        {
            hit = default;
            if (!IsReady) return false;
            var handle = SdfSystem.Handle;
            var r = new AgesSdfRay { max_t = maxDistance, radius = radius };
            for (int a = 0; a < 3; ++a)
            {
                r.origin[a] = ray.origin[a];
                r.direction[a] = ray.direction[a];
            }
            AgesSdfRayHit h;
            if (handle.Api.query_rays(handle.Context, _scene, &r, &h, 0, 1) != AgesAbiH.AGES_OK) return false;
            hit = h;
            return h.hit != 0;
        }

        /// <summary>Burst jobs over many points. `results` must be as long as `points`.</summary>
        public JobHandle ScheduleDistances(NativeArray<float3> points, float maxDistance,
            NativeArray<AgesSdfDistanceResult> results, JobHandle dependsOn = default)
        {
            if (!IsReady || points.Length == 0) return dependsOn;
            if (results.Length < points.Length) throw new ArgumentException("results is shorter than points", nameof(results));
            var job = new SdfDistanceJob { scene = _scene, maxDistance = maxDistance, points = points, results = results }
                .Schedule(SdfDistanceJob.Slices(points.Length), 1, dependsOn);
            SdfSystem.Handle.AddDependency(job);
            return job;
        }

        public JobHandle ScheduleRaycasts(NativeArray<AgesSdfRay> rays, NativeArray<AgesSdfRayHit> hits, JobHandle dependsOn = default)
        {
            if (!IsReady || rays.Length == 0) return dependsOn;
            if (hits.Length < rays.Length) throw new ArgumentException("hits is shorter than rays", nameof(hits));
            var job = new SdfRayJob { scene = _scene, rays = rays, hits = hits }.Schedule(SdfRayJob.Slices(rays.Length), 1, dependsOn);
            SdfSystem.Handle.AddDependency(job);
            return job;
        }
    }
}
