// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using Unity.Burst;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Geometry
{
    /// <summary>What Burst jobs read to call ages_geom.</summary>
    public static class GeomShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesGeomApi>> Slot = SharedStatic<ApiSlot<AgesGeomApi>>.GetOrCreate<Key>();
    }

    /// <summary>Who owns a native mesh; stored in its user value so orphans can be found.</summary>
    public enum MeshOwner
    {
        /// <summary>Owned by a managed object of this scripting domain: destroyed after a domain reload.</summary>
        Transient = 1,
        /// <summary>Owned by an editor tool that adopts it again after a domain reload.</summary>
        Editor = 2,
    }

    /// <summary>
    /// The geom system: its handle, the jobs that touch it and the lifetime of its objects.
    /// All members are main thread only.
    ///
    /// Creating and destroying are MAIN calls (never concurrent with anything), so while
    /// jobs run, destroys wait in a queue and new meshes come from a few spares made ahead.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class GeomSystem
    {
        public const string Name = "geom";
        public const string PackageName = "com.twest.ages.geom";
        const ulong TagMagic = 0xA9E5UL << 48;
        const int SpareCount = 4;
        const string SpatialKey = "Ages.Geometry.Spatials";

        static SystemHandle<AgesGeomApi> s_Handle;
        static bool s_Configured;
        static uint s_Domain = NewDomainId();
        static JobHandle s_Jobs;
        static readonly Stack<ulong> s_Spares = new Stack<ulong>();
        static readonly List<(bool spatial, ulong id)> s_Doomed = new List<(bool, ulong)>();
        static readonly List<(ulong spatial, ulong mesh)> s_Spatials = new List<(ulong, ulong)>();
        static bool s_WantSpares;

        static uint NewDomainId() => (uint)Guid.NewGuid().GetHashCode();

        public static SystemHandle<AgesGeomApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesGeomApi>(Name, PackageName, AgesGeomH.AGES_GEOM_API_MAJOR, GeomShared.Slot);
                    s_Handle.Closed += OnClosed;
                }
                return s_Handle;
            }
        }

        /// <summary>Loads the library (once) and gives it Unity's triangle facing and UV origin.</summary>
        public static SystemHandle<AgesGeomApi> Open(string path = null)
        {
            var h = Handle;
            h.Open(path);
            if (!s_Configured)
            {
                var config = new AgesGeomConfig
                {
                    size = (uint)sizeof(AgesGeomConfig),
                    version = AgesGeomH.AGES_GEOM_CONFIG_VERSION,
                    facing = AgesGeomH.AGES_GEOM_FACING_AB_AC,
                    uv_origin = AgesGeomH.AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT,
                };
                CompleteAll();
                AgesCore.Check(h.Api.config_set(h.Context, &config), "ages_geom config_set");
                s_Configured = true;
            }
            return h;
        }

        public static ulong OwnerTag(MeshOwner owner) => TagMagic | ((ulong)owner << 40) | s_Domain;

        static bool IsStaleTransient(ulong user) =>
            (user & (0xFFFFUL << 48)) == TagMagic && (MeshOwner)((user >> 40) & 0xFF) == MeshOwner.Transient &&
            (uint)user != s_Domain;

        // ---- jobs ----------------------------------------------------------------

        /// <summary>Registers a job that calls into the library: MAIN calls and swaps wait for it.</summary>
        internal static void Track(JobHandle job)
        {
            s_Jobs = JobHandle.CombineDependencies(s_Jobs, job);
            Handle.AddDependency(job);
        }

        /// <summary>No job is calling into the library.</summary>
        public static bool IsIdle => s_Jobs.IsCompleted;

        /// <summary>Completes every geometry job and finishes finished operations.</summary>
        public static void CompleteAll()
        {
            s_Jobs.Complete();
            s_Jobs = default;
            GeometryOp.Pump();
        }

        // ---- object lifetime -----------------------------------------------------

        internal static AgesGeomMesh CreateMesh(MeshOwner owner)
        {
            var h = Open();
            if (!IsIdle)
            {
                s_WantSpares = true;
                if (owner == MeshOwner.Transient && s_Spares.Count > 0) return new AgesGeomMesh { id = s_Spares.Pop() };
                CompleteAll();
            }
            AgesGeomMesh mesh;
            AgesCore.Check(h.Api.mesh_create(h.Context, OwnerTag(owner), &mesh), "ages_geom mesh_create");
            return mesh;
        }

        internal static AgesGeomSpatial CreateSpatial(AgesGeomMesh mesh, uint flags)
        {
            var h = Open();
            CompleteAll();
            AgesGeomSpatial spatial;
            AgesCore.Check(h.Api.spatial_create(h.Context, mesh, flags, &spatial), "ages_geom spatial_create");
            s_Spatials.Add((spatial.id, mesh.id));
            SaveSpatials();
            return spatial;
        }

        internal static void DestroyMesh(ulong id) => Destroy(false, id);
        internal static void DestroySpatial(ulong id) => Destroy(true, id);

        static void Destroy(bool spatial, ulong id)
        {
            if (id == 0 || s_Handle == null || !s_Handle.IsAttached) return;
            s_Doomed.Add((spatial, id)); // callers queue a mesh's spatials before the mesh
            FlushDoomed();
        }

        static void FlushDoomed()
        {
            if (s_Doomed.Count == 0 || !IsIdle || s_Handle == null || !s_Handle.IsAttached) return;
            s_Jobs.Complete();
            bool spatials = false;
            foreach (var (spatial, id) in s_Doomed)
            {
                if (spatial)
                {
                    Report(s_Handle.Api.spatial_destroy(s_Handle.Context, new AgesGeomSpatial { id = id }), "spatial_destroy");
                    s_Spatials.RemoveAll(s => s.spatial == id);
                    spatials = true;
                }
                else Report(s_Handle.Api.mesh_destroy(s_Handle.Context, new AgesGeomMesh { id = id }), "mesh_destroy");
            }
            s_Doomed.Clear();
            if (spatials) SaveSpatials();
        }

        static void Report(int result, string what)
        {
            if (result < 0) Debug.LogWarning($"[ages:geom] {what} failed: {AgesCore.ResultName(result)} ({result})");
        }

        static void Pump()
        {
            GeometryOp.Pump();
            if (!IsIdle || s_Handle == null || !s_Handle.IsAttached) return;
            FlushDoomed();
            if (!s_WantSpares) return;
            while (s_Spares.Count < SpareCount)
            {
                AgesGeomMesh mesh;
                if (s_Handle.Api.mesh_create(s_Handle.Context, OwnerTag(MeshOwner.Transient), &mesh) < 0) break;
                s_Spares.Push(mesh.id);
            }
        }

        static void OnClosed()
        {
            s_Configured = false;
            s_Spares.Clear();
            s_Doomed.Clear();
            s_Spatials.Clear();
            SaveSpatials();
        }

        /// <summary>Handle id and owner value of every live native mesh.</summary>
        public static List<(ulong id, ulong user)> ListMeshes()
        {
            var h = Open();
            uint count = 0;
            AgesCore.Check(h.Api.mesh_list(h.Context, null, 0, &count), "ages_geom mesh_list");
            var result = new List<(ulong, ulong)>((int)count);
            if (count == 0) return result;
            var entries = new AgesGeomMeshEntry[count];
            fixed (AgesGeomMeshEntry* p = entries)
                AgesCore.Check(h.Api.mesh_list(h.Context, p, count, &count), "ages_geom mesh_list");
            for (int i = 0; i < entries.Length && i < count; i++) result.Add((entries[i].mesh.id, entries[i].user));
            return result;
        }

        // ---- domain reload -------------------------------------------------------

        static void SaveSpatials()
        {
#if UNITY_EDITOR
            var text = new StringBuilder();
            foreach (var (spatial, mesh) in s_Spatials) text.Append(spatial).Append(':').Append(mesh).Append(';');
            UnityEditor.SessionState.SetString(SpatialKey, text.ToString());
#endif
        }

        static void LoadSpatials()
        {
#if UNITY_EDITOR
            s_Spatials.Clear();
            foreach (string pair in UnityEditor.SessionState.GetString(SpatialKey, "").Split(';'))
            {
                int colon = pair.IndexOf(':');
                if (colon > 0 && ulong.TryParse(pair.Substring(0, colon), out ulong s) &&
                    ulong.TryParse(pair.Substring(colon + 1), out ulong m))
                    s_Spatials.Add((s, m));
            }
#endif
        }

        /// <summary>
        /// Destroys transient meshes (and their spatials) left by an earlier scripting
        /// domain, whose managed owners died without Dispose. Returns how many meshes.
        /// </summary>
        public static int DestroyOrphans()
        {
            var h = Open();
            CompleteAll();
            if (s_Spatials.Count == 0) LoadSpatials();
            var stale = new HashSet<ulong>();
            foreach (var (id, user) in ListMeshes())
                if (IsStaleTransient(user)) stale.Add(id);
            // A spatial has no owner value of its own: it goes with its mesh.
            foreach (var (spatial, mesh) in s_Spatials)
                if (stale.Contains(mesh)) s_Doomed.Add((true, spatial));
            foreach (ulong id in stale) s_Doomed.Add((false, id));
            s_Spares.Clear();
            FlushDoomed();
            return stale.Count;
        }

        /// <summary>What a domain reload does to the binding, for tests: new owner tag, then cleanup.</summary>
        public static int SimulateDomainReload()
        {
            CompleteAll();
            SaveSpatials();
            s_Spares.Clear();
            s_Spatials.Clear();
            s_Domain = NewDomainId();
            s_Configured = false;
            return DestroyOrphans();
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= BeforeReload;
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += BeforeReload;
            UnityEditor.EditorApplication.update -= Pump;
            UnityEditor.EditorApplication.update += Pump;
            if (!AgesHost.WasInitialized || !handle.TryAttach()) return;
            UnityEditor.EditorApplication.delayCall += () =>
            {
                try { if (handle.IsAttached) DestroyOrphans(); }
                catch (Exception e) { Debug.LogException(e); }
            };
        }

        static void BeforeReload()
        {
            CompleteAll();
            FlushDoomed();
            SaveSpatials();
        }
#endif

        // ---- player loop ---------------------------------------------------------

        struct GeomPump { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(Initialization)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList ?? Array.Empty<PlayerLoopSystem>());
                if (list.Exists(s => s.type == typeof(GeomPump))) return;
                list.Add(new PlayerLoopSystem { type = typeof(GeomPump), updateDelegate = Pump });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }
    }
}
