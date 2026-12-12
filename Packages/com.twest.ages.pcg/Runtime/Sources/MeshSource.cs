// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Pcg
{
    /// <summary>The triangles of a mesh (this object's mesh filter by default).</summary>
    [AddComponentMenu("AGES/Procedural Graph/Mesh Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/MeshSource.png")]
    public sealed unsafe class MeshSource : ProceduralSource
    {
        [Tooltip("Read from this filter; empty uses the one on this object. Players need Read/Write enabled on the mesh.")]
        public MeshFilter meshFilter;

        Mesh _mesh;

        MeshFilter Filter => meshFilter != null ? meshFilter : GetComponent<MeshFilter>();

        public override void Poll()
        {
            base.Poll();
            var filter = Filter;
            var mesh = filter != null ? filter.sharedMesh : null;
            if (mesh == _mesh) return;
            _mesh = mesh;
            MarkDirty();
        }

        public override void Push(PushContext context)
        {
            var filter = Filter;
            var mesh = filter != null ? filter.sharedMesh : null;
            if (mesh == null) return;

            using var readable = Mesh.AcquireReadOnlyMeshData(mesh);
            var data = readable[0];
            int vertices = data.vertexCount;
            var positions = new NativeArray<Vector3>(vertices, Allocator.Temp);
            data.GetVertices(positions);

            int indexCount = 0;
            for (int s = 0; s < data.subMeshCount; s++)
            {
                var sub = data.GetSubMesh(s);
                if (sub.topology == MeshTopology.Triangles) indexCount += sub.indexCount;
            }
            var indices = new NativeArray<int>(indexCount, Allocator.Temp);
            for (int s = 0, at = 0; s < data.subMeshCount; s++)
            {
                var sub = data.GetSubMesh(s);
                if (sub.topology != MeshTopology.Triangles) continue;
                data.GetIndices(indices.GetSubArray(at, sub.indexCount), s);
                at += sub.indexCount;
            }

            var normals = default(NativeArray<Vector3>);
            var colors = default(NativeArray<Color>);
            var uv = default(NativeArray<Vector2>);
            var desc = new AgesPcgMeshDesc
            {
                size = (uint)sizeof(AgesPcgMeshDesc),
                version = AgesPcgH.AGES_PCG_MESH_DESC_VERSION,
                positions = AgesCore.ReadView(positions),
                indices = AgesCore.ReadView(indices),
            };
            if (data.HasVertexAttribute(VertexAttribute.Normal))
            {
                normals = new NativeArray<Vector3>(vertices, Allocator.Temp);
                data.GetNormals(normals);
                desc.normals = AgesCore.ReadView(normals);
            }
            if (data.HasVertexAttribute(VertexAttribute.Color))
            {
                colors = new NativeArray<Color>(vertices, Allocator.Temp);
                data.GetColors(colors);
                desc.colors = AgesCore.ReadView(colors);
            }
            if (data.HasVertexAttribute(VertexAttribute.TexCoord0))
            {
                uv = new NativeArray<Vector2>(vertices, Allocator.Temp);
                data.GetUVs(0, uv);
                desc.uv0 = AgesCore.ReadView(uv);
            }
            var t = filter.transform;
            context.Set(AgesPcgH.AGES_PCG_SOURCE_MESH, &desc, context.Transform(t.position, t.rotation, t.lossyScale));
            positions.Dispose();
            indices.Dispose();
            if (normals.IsCreated) normals.Dispose();
            if (colors.IsCreated) colors.Dispose();
            if (uv.IsCreated) uv.Dispose();
        }
    }
}
