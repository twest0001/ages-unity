// CONTRACT FILE (lead-owned). Scene registry: meshes + instances -> scene GPU buffers.
// v1 keeps it simple: any mesh-set change rebuilds the geometry buffers; any instance change re-uploads the instance buffer.
using System.Collections.Generic;
using UnityEngine;

namespace VirtualGeometry
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGScene
    {
        /// <summary>Global on/off (compare toggle). When false the feature records nothing and components show their fallback.</summary>
        public static bool Enabled = true;

        /// <summary>Bumped whenever any scene buffer content changes. Consumers can cache against it.</summary>
        public static int Version { get; private set; }

        public static GraphicsBuffer ClusterBuffer { get; private set; }
        public static GraphicsBuffer VertexBuffer { get; private set; }
        public static GraphicsBuffer TriangleBuffer { get; private set; }
        public static GraphicsBuffer InstanceBuffer { get; private set; }
        public static GraphicsBuffer MaterialBuffer { get; private set; }
        /// <summary>VGMeshInfo per mesh, indexed by VGInstance.meshIndex (culling).</summary>
        public static GraphicsBuffer MeshInfoBuffer { get; private set; }
        /// <summary>float4 per instance: world-space sphere (xyz centre, w radius) around its bounds. The instance cull
        /// tests it before reading the 144-byte VGInstance.</summary>
        public static GraphicsBuffer InstanceSphereBuffer { get; private set; }

        public static int InstanceCount { get; private set; }
        /// <summary>Instances registered now (before the next upload makes them <see cref="InstanceCount"/>).</summary>
        public static int RegisteredCount => s_Instances.Count - s_FreeHandles.Count;
        public static int ClusterCount { get; private set; }

        /// <summary>CPU copies of what is on the GPU (absolute offsets). Read-only for consumers.</summary>
        public static IReadOnlyList<VGCluster> Clusters => s_GpuClusters;
        public static IReadOnlyList<VGInstance> Instances => s_GpuInstances;

        struct MeshEntry { public VGMeshAsset asset; public int refCount; public uint firstCluster, vertexBase, triangleBase; }
        struct InstanceRecord { public bool alive; public VGMeshAsset mesh; public Matrix4x4 localToWorld; public VGMaterial[] materials; }

        static readonly List<MeshEntry> s_Meshes = new List<MeshEntry>();
        static readonly List<InstanceRecord> s_Instances = new List<InstanceRecord>();
        static readonly Stack<int> s_FreeHandles = new Stack<int>();
        static readonly List<VGCluster> s_GpuClusters = new List<VGCluster>();
        static readonly List<VGInstance> s_GpuInstances = new List<VGInstance>();
        static bool s_GeometryDirty, s_InstancesDirty;

        public static int AddInstance(VGMeshAsset mesh, Matrix4x4 localToWorld, VGMaterial[] materials = null)
        {
            if (mesh == null) return -1;
            int idx = FindMesh(mesh);
            if (idx < 0) { s_Meshes.Add(new MeshEntry { asset = mesh, refCount = 1 }); s_GeometryDirty = true; }
            else { var e = s_Meshes[idx]; e.refCount++; s_Meshes[idx] = e; }

            var rec = new InstanceRecord { alive = true, mesh = mesh, localToWorld = localToWorld, materials = materials };
            int handle;
            if (s_FreeHandles.Count > 0) { handle = s_FreeHandles.Pop(); s_Instances[handle] = rec; }
            else { handle = s_Instances.Count; s_Instances.Add(rec); }
            s_InstancesDirty = true;
            return handle;
        }

        public static void UpdateInstance(int handle, Matrix4x4 localToWorld)
        {
            if (!IsAlive(handle)) return;
            var r = s_Instances[handle]; r.localToWorld = localToWorld; s_Instances[handle] = r;
            s_InstancesDirty = true;
        }

        public static void SetMaterials(int handle, VGMaterial[] materials)
        {
            if (!IsAlive(handle)) return;
            var r = s_Instances[handle]; r.materials = materials; s_Instances[handle] = r;
            s_InstancesDirty = true;
        }

        public static void RemoveInstance(int handle)
        {
            if (!IsAlive(handle)) return;
            int idx = FindMesh(s_Instances[handle].mesh);
            if (idx >= 0)
            {
                var e = s_Meshes[idx]; e.refCount--;
                if (e.refCount <= 0) { s_Meshes.RemoveAt(idx); s_GeometryDirty = true; } else s_Meshes[idx] = e;
            }
            s_Instances[handle] = default;
            s_FreeHandles.Push(handle);
            s_InstancesDirty = true;
            if (s_FreeHandles.Count == s_Instances.Count)
            {
                // Scene empty: drop the dead records so a scene of millions does not keep their memory.
                s_Instances.Clear(); s_Instances.TrimExcess();
                s_FreeHandles.Clear(); s_FreeHandles.TrimExcess();
            }
        }

        /// <summary>Removes every instance (and so every mesh): for tests and tools that must start from an empty scene.</summary>
        public static void RemoveAllInstances()
        {
            for (int h = s_Instances.Count - 1; h >= 0; h--) RemoveInstance(h);
            s_Instances.Clear(); s_FreeHandles.Clear(); s_Meshes.Clear();
            s_InstancesDirty = s_GeometryDirty = true;
        }

        static bool IsAlive(int h) => h >= 0 && h < s_Instances.Count && s_Instances[h].alive;

        static int FindMesh(VGMeshAsset m)
        {
            for (int i = 0; i < s_Meshes.Count; i++) if (s_Meshes[i].asset == m) return i;
            return -1;
        }

        /// <summary>Uploads pending changes. Called by the renderer feature once per frame before recording.</summary>
        public static void EnsureGpuData()
        {
            VGLayout.Validate();
            if (s_GeometryDirty) { RebuildGeometry(); RebuildMeshInfo(); }
            if (s_InstancesDirty || s_GeometryDirty) { RebuildInstances(); RebuildInstanceSpheres(); }
            s_GeometryDirty = s_InstancesDirty = false;
        }

        static void RebuildGeometry()
        {
            s_GpuClusters.Clear();
            var verts = new List<VGVertex>();
            var tris = new List<uint>();
            for (int m = 0; m < s_Meshes.Count; m++)
            {
                var e = s_Meshes[m];
                var a = e.asset;
                string err = a != null ? a.Validate() : "missing asset";
                if (err != null) Debug.LogError($"VirtualGeometry: mesh '{(a != null ? a.name : "null")}' invalid: {err}");
                e.firstCluster = (uint)s_GpuClusters.Count; e.vertexBase = (uint)verts.Count; e.triangleBase = (uint)tris.Count;
                s_Meshes[m] = e;
                if (a == null) continue;
                foreach (var c0 in a.clusters)
                {
                    var c = c0;
                    c.vertexOffset += e.vertexBase;
                    c.triangleOffset += e.triangleBase;
                    s_GpuClusters.Add(c);
                }
                verts.AddRange(a.vertices);
                tris.AddRange(a.triangles);
            }
            ClusterCount = s_GpuClusters.Count;
            Upload(ref s_ClusterBuf, s_GpuClusters, VGLayout.ClusterStride); ClusterBuffer = s_ClusterBuf;
            Upload(ref s_VertexBuf, verts, VGLayout.VertexStride); VertexBuffer = s_VertexBuf;
            Upload(ref s_TriangleBuf, tris, VGLayout.TriangleStride); TriangleBuffer = s_TriangleBuf;
            Version++;
        }

        static void RebuildInstances()
        {
            s_GpuInstances.Clear();
            var mats = new List<VGMaterial>();
            foreach (var r in s_Instances)
            {
                if (!r.alive) continue;
                int mi = FindMesh(r.mesh);
                if (mi < 0) continue;
                var e = s_Meshes[mi];
                uint matBase = (uint)mats.Count;
                int slots = Mathf.Max(1, r.mesh.materialSlotCount);
                for (int s = 0; s < slots; s++)
                    mats.Add(r.materials != null && r.materials.Length > 0 ? r.materials[Mathf.Min(s, r.materials.Length - 1)] : VGMaterial.Default);
                s_GpuInstances.Add(VGLodMath.MakeInstance(r.localToWorld, r.mesh.bounds, e.firstCluster, (uint)r.mesh.clusters.Length, matBase, (uint)mi));
            }
            InstanceCount = s_GpuInstances.Count;
            if (s_GpuInstances.Capacity > 2 * InstanceCount + 4096) s_GpuInstances.TrimExcess();
            Upload(ref s_InstanceBuf, s_GpuInstances, VGLayout.InstanceStride); InstanceBuffer = s_InstanceBuf;
            Upload(ref s_MaterialBuf, mats, VGLayout.MaterialStride); MaterialBuffer = s_MaterialBuf;
            Version++;
        }

        static GraphicsBuffer s_ClusterBuf, s_VertexBuf, s_TriangleBuf, s_InstanceBuf, s_MaterialBuf, s_MeshInfoBuf, s_InstanceSphereBuf;
        static readonly List<VGMeshInfo> s_MeshInfo = new List<VGMeshInfo>();
        static readonly List<Vector4> s_InstanceSpheres = new List<Vector4>();

        // World sphere around each instance's world AABB (the AABB the instance cull tests), in s_GpuInstances order.
        static void RebuildInstanceSpheres()
        {
            s_InstanceSpheres.Clear();
            if (s_InstanceSpheres.Capacity < s_GpuInstances.Count) s_InstanceSpheres.Capacity = s_GpuInstances.Count;
            foreach (var i in s_GpuInstances)
            {
                Vector3 c = i.localBoundsCenter, e = i.localBoundsExtents;
                var center = new Vector3(Dot(i.localToWorld0, c) + i.localToWorld0.w, Dot(i.localToWorld1, c) + i.localToWorld1.w, Dot(i.localToWorld2, c) + i.localToWorld2.w);
                var extents = new Vector3(AbsDot(i.localToWorld0, e), AbsDot(i.localToWorld1, e), AbsDot(i.localToWorld2, e));
                s_InstanceSpheres.Add(new Vector4(center.x, center.y, center.z, extents.magnitude * 1.0001f + 1e-4f));
            }
            if (s_InstanceSpheres.Capacity > 2 * s_InstanceSpheres.Count + 4096) s_InstanceSpheres.TrimExcess();
            Upload(ref s_InstanceSphereBuf, s_InstanceSpheres, 16); InstanceSphereBuffer = s_InstanceSphereBuf;

            static float Dot(Vector4 r, Vector3 v) => r.x * v.x + r.y * v.y + r.z * v.z;
            static float AbsDot(Vector4 r, Vector3 v) => Mathf.Abs(r.x) * v.x + Mathf.Abs(r.y) * v.y + Mathf.Abs(r.z) * v.z;
        }

        // One VGMeshInfo per registered mesh, in s_Meshes order (= VGInstance.meshIndex).
        static void RebuildMeshInfo()
        {
            s_MeshInfo.Clear();
            for (int m = 0; m < s_Meshes.Count; m++)
            {
                var a = s_Meshes[m].asset;
                var info = new VGMeshInfo();
                if (a != null && a.clusters.Length > 0)
                {
                    Vector3 b = a.bounds.center;
                    float reach = 0f;
                    foreach (var c in a.clusters)
                    {
                        reach = Mathf.Max(reach, Vector3.Distance(c.lodSphere, b) + c.lodSphere.w);
                        reach = Mathf.Max(reach, Vector3.Distance(c.parentLodSphere, b) + c.parentLodSphere.w);
                    }
                    info.lodReach = reach * 1.0001f + 1e-6f;
                    if (VGMeshAsset.IsSortedForCulling(a.clusters) && !float.IsNaN(reach) && !float.IsInfinity(reach))
                        info.flags = VGMeshInfo.SortedByParentError;
                }
                s_MeshInfo.Add(info);
            }
            Upload(ref s_MeshInfoBuf, s_MeshInfo, VGLayout.MeshInfoStride); MeshInfoBuffer = s_MeshInfoBuf;
        }

        static void Upload<T>(ref GraphicsBuffer buf, List<T> data, int stride) where T : struct
        {
            int count = Mathf.Max(1, data.Count);
            if (buf == null || buf.count < count || buf.stride != stride)
            {
                buf?.Release();
                // Power of two up to 1M elements, then +25%: 5M instances would otherwise take 8M x 144 bytes.
                long size = count <= 1 << 20 ? Mathf.NextPowerOfTwo(count) : count + (long)count / 4;
                buf = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)System.Math.Min(size, int.MaxValue / stride), stride);
            }
            if (data.Count > 0) buf.SetData(data);
        }

#if UNITY_EDITOR
        // The buffers outlive Play sessions; free them before a reload, or Unity reports them as leaked.
        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload()
        {
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += ReleaseGpuData;
            UnityEditor.EditorApplication.quitting += ReleaseGpuData;
        }
#else
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void HookQuit() => Application.quitting += ReleaseGpuData;
#endif

        /// <summary>Releases GPU buffers (domain unload / tests). Registrations are kept and re-uploaded on next EnsureGpuData.</summary>
        public static void ReleaseGpuData()
        {
            s_ClusterBuf?.Release(); s_VertexBuf?.Release(); s_TriangleBuf?.Release(); s_InstanceBuf?.Release(); s_MaterialBuf?.Release();
            s_MeshInfoBuf?.Release(); s_InstanceSphereBuf?.Release();
            s_ClusterBuf = s_VertexBuf = s_TriangleBuf = s_InstanceBuf = s_MaterialBuf = s_MeshInfoBuf = s_InstanceSphereBuf = null;
            ClusterBuffer = VertexBuffer = TriangleBuffer = InstanceBuffer = MaterialBuffer = MeshInfoBuffer = InstanceSphereBuffer = null;
            s_GeometryDirty = s_InstancesDirty = true;
        }
    }
}
