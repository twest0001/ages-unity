// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// An editable triangle mesh inside ages_geom. Main thread only. Dispose it when
    /// done; a domain reload destroys the ones that were not.
    ///
    /// Each mesh tracks the jobs that read and write it, so operations scheduled on the
    /// same mesh run one after another and calls on this thread wait for them.
    /// </summary>
    public sealed unsafe partial class AgesMesh : IDisposable
    {
        internal AgesGeomMesh handle;
        internal JobHandle writer, readers;
        internal readonly List<AgesSpatial> spatials = new List<AgesSpatial>();
        /// <summary>Which of Unity's UV channels hold data (bit i = channel i).</summary>
        internal int uvMask;
        /// <summary>Submeshes of the imported mesh, kept so material slots stay where they were.</summary>
        internal int submeshCount;

        public AgesMesh(MeshOwner owner = MeshOwner.Transient) => handle = GeomSystem.CreateMesh(owner);

        AgesMesh(AgesGeomMesh existing) => handle = existing;

        /// <summary>
        /// Wraps a native mesh that is still alive (an editor tool after a domain reload),
        /// or returns null. `uvMask` and `submeshCount` are what the old wrapper had.
        /// </summary>
        public static AgesMesh Adopt(ulong id, int uvMask, int submeshCount)
        {
            if (id == 0) return null;
            var h = GeomSystem.Open();
            var info = new AgesGeomMeshInfo { size = (uint)sizeof(AgesGeomMeshInfo), version = AgesGeomH.AGES_GEOM_MESH_INFO_VERSION };
            if (h.Api.mesh_info(h.Context, new AgesGeomMesh { id = id }, &info) < 0) return null;
            return new AgesMesh(new AgesGeomMesh { id = id }) { uvMask = uvMask, submeshCount = submeshCount };
        }

        public AgesGeomMesh Handle => handle;
        public ulong Id => handle.id;
        public bool IsValid => handle.id != 0;
        public int UvChannelMask => uvMask;
        public int SourceSubmeshCount => submeshCount;

        /// <summary>The jobs a reader of this mesh must wait for.</summary>
        public JobHandle ReadDependency => writer;
        /// <summary>The jobs a writer of this mesh must wait for.</summary>
        public JobHandle WriteDependency => JobHandle.CombineDependencies(writer, readers);

        /// <summary>No job is using the mesh.</summary>
        public bool IsIdle => writer.IsCompleted && readers.IsCompleted;

        internal void CompleteWriter()
        {
            ThrowIfDisposed();
            if (writer.Equals(default(JobHandle))) return;
            writer.Complete();
            writer = default;
            GeometryOp.Pump();
        }

        /// <summary>Waits for every job that uses the mesh.</summary>
        public void Complete()
        {
            ThrowIfDisposed();
            WriteDependency.Complete();
            writer = default;
            readers = default;
            GeometryOp.Pump();
        }

        internal void ThrowIfDisposed()
        {
            if (handle.id == 0) throw new ObjectDisposedException(nameof(AgesMesh));
        }

        internal void Check(int result, string what)
        {
            AgesHost.DrainLog();
            if (result < 0) throw new AgesException($"ages_geom {what}: {GeometryReport.Describe(result)}", result);
        }

        public AgesGeomMeshInfo Info
        {
            get
            {
                CompleteWriter();
                var h = GeomSystem.Open();
                var info = new AgesGeomMeshInfo { size = (uint)sizeof(AgesGeomMeshInfo), version = AgesGeomH.AGES_GEOM_MESH_INFO_VERSION };
                Check(h.Api.mesh_info(h.Context, handle, &info), "mesh_info");
                return info;
            }
        }

        public int TriangleCount => Info.triangle_count;
        public int VertexCount => Info.vertex_count;

        public Bounds Bounds
        {
            get
            {
                var i = Info;
                var min = new Vector3(i.bounds_min.x, i.bounds_min.y, i.bounds_min.z);
                var max = new Vector3(i.bounds_max.x, i.bounds_max.y, i.bounds_max.z);
                var b = new Bounds();
                b.SetMinMax(min, max);
                return b;
            }
        }

        /// <summary>Open edges, bowties, degenerate triangles, components, area and volume.</summary>
        public AgesGeomMeshCheck CheckMesh(bool selfIntersections = false)
        {
            CompleteWriter();
            var h = GeomSystem.Open();
            var check = new AgesGeomMeshCheck { size = (uint)sizeof(AgesGeomMeshCheck), version = AgesGeomH.AGES_GEOM_MESH_CHECK_VERSION };
            Check(h.Api.mesh_check(h.Context, handle, selfIntersections ? AgesGeomH.AGES_GEOM_CHECK_SELF_INTERSECTIONS : 0u, &check),
                  "mesh_check");
            return check;
        }

        /// <summary>Signed volume: positive for a closed mesh that faces outward.</summary>
        public double Volume => CheckMesh().volume;

        // ---- content -------------------------------------------------------------

        /// <summary>Replaces the contents with a primitive built around the origin.</summary>
        public AgesMesh SetPrimitive(PrimitiveKind kind, Vector3 extents, Vector3Int steps = default,
                                     PrimitiveFlags flags = PrimitiveFlags.None, int materialId = 0)
        {
            Complete();
            var h = GeomSystem.Open();
            var desc = new AgesGeomPrimitiveDesc
            {
                size = (uint)sizeof(AgesGeomPrimitiveDesc),
                version = AgesGeomH.AGES_GEOM_PRIMITIVE_DESC_VERSION,
                kind = (int)kind,
                flags = (uint)flags,
                extents = GeomMath.Vec(extents),
                material_id = materialId,
            };
            desc.steps[0] = (uint)Mathf.Max(0, steps.x);
            desc.steps[1] = (uint)Mathf.Max(0, steps.y);
            desc.steps[2] = (uint)Mathf.Max(0, steps.z);
            Check(h.Api.mesh_set_primitive(h.Context, handle, &desc), "mesh_set_primitive");
            uvMask = (flags & PrimitiveFlags.NoUvs) != 0 ? 0 : 1;
            submeshCount = materialId + 1;
            return this;
        }

        public static AgesMesh Primitive(PrimitiveKind kind, Vector3 extents, Vector3Int steps = default,
                                         PrimitiveFlags flags = PrimitiveFlags.None, int materialId = 0,
                                         MeshOwner owner = MeshOwner.Transient) =>
            new AgesMesh(owner).SetPrimitive(kind, extents, steps, flags, materialId);

        public void CopyFrom(AgesMesh source)
        {
            source.CompleteWriter();
            Complete();
            var h = GeomSystem.Open();
            Check(h.Api.mesh_copy(h.Context, source.handle, handle), "mesh_copy");
            uvMask = source.uvMask;
            submeshCount = source.submeshCount;
        }

        public AgesMesh Clone(MeshOwner owner = MeshOwner.Transient)
        {
            var copy = new AgesMesh(owner);
            copy.CopyFrom(this);
            return copy;
        }

        /// <summary>Appends `source`, placed by `sourceToThis` (position, rotation, scale).</summary>
        public void Append(AgesMesh source, Matrix4x4? sourceToThis = null)
        {
            source.CompleteWriter();
            Complete();
            var h = GeomSystem.Open();
            AgesTransform t = sourceToThis.HasValue ? GeomMath.Transform(sourceToThis.Value) : default;
            Check(h.Api.mesh_append(h.Context, handle, source.handle, sourceToThis.HasValue ? &t : null), "mesh_append");
            uvMask |= source.uvMask;
            submeshCount = Mathf.Max(submeshCount, source.submeshCount);
        }

        public void Transform(Matrix4x4 matrix)
        {
            Complete();
            var h = GeomSystem.Open();
            AgesTransform t = GeomMath.Transform(matrix);
            Check(h.Api.mesh_transform(h.Context, handle, &t), "mesh_transform");
        }

        /// <summary>Removes gaps in vertex and triangle ids.</summary>
        public void Compact()
        {
            Complete();
            var h = GeomSystem.Open();
            Check(h.Api.mesh_compact(h.Context, handle), "mesh_compact");
        }

        /// <summary>Gives every triangle one material id (or polygroup).</summary>
        public void FillTriangles(TriangleKey key, int value)
        {
            Complete();
            var h = GeomSystem.Open();
            Check(h.Api.mesh_fill_triangles(h.Context, handle, (int)key, value), "mesh_fill_triangles");
            if (key == TriangleKey.Material) submeshCount = Mathf.Max(submeshCount, value + 1);
        }

        public void Dispose()
        {
            if (handle.id == 0) return;
            WriteDependency.Complete();
            for (int i = spatials.Count - 1; i >= 0; i--) spatials[i].Dispose();
            ulong id = handle.id;
            handle = default;
            writer = default;
            readers = default;
            GeomSystem.DestroyMesh(id);
        }
    }
}
