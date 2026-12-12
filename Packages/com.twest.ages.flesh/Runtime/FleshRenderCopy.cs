// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Flesh
{
    /// <summary>Vertex stream 0 of a render copy: deform_range writes straight into it.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct FleshVertex
    {
        public float3 position;
        public float3 normal;
        public float4 tangent;
    }

    /// <summary>
    /// The skinned renderer stops drawing (its bones keep animating) and a child MeshRenderer
    /// draws a dynamic copy of the mesh that the library deforms.
    /// </summary>
    sealed class FleshRenderCopy : IDisposable
    {
        readonly SkinnedMeshRenderer _source;
        readonly bool _wasOff;
        GameObject _go;
        public readonly Mesh Mesh;
        public readonly MeshRenderer Renderer;
        public readonly int VertexCount;
        public readonly FleshVertex[] Rest;

        public FleshRenderCopy(SkinnedMeshRenderer source, Mesh original)
        {
            _source = source;
            _wasOff = source.forceRenderingOff;
            var positions = original.vertices;
            var normals = original.normals;
            var tangents = original.tangents;
            VertexCount = positions.Length;
            Rest = new FleshVertex[VertexCount];
            for (int i = 0; i < VertexCount; i++)
                Rest[i] = new FleshVertex
                {
                    position = positions[i],
                    normal = i < normals.Length ? (float3)normals[i] : new float3(0, 1, 0),
                    tangent = i < tangents.Length ? (float4)tangents[i] : new float4(1, 0, 0, 1),
                };

            Mesh = new Mesh { name = original.name + " (AGES flesh)", hideFlags = HideFlags.DontSave };
            Mesh.MarkDynamic();
            var colors = original.colors32;
            var uv = original.uv;
            bool hasColors = colors.Length == VertexCount, hasUv = uv.Length == VertexCount;
            Mesh.SetVertexBufferParams(VertexCount,
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4, 0));
            Mesh.SetVertexBufferData(Rest, 0, 0, VertexCount, 0);
            if (hasUv) Mesh.uv = uv;
            if (hasColors) Mesh.colors32 = colors;
            Mesh.indexFormat = original.indexFormat;
            Mesh.subMeshCount = original.subMeshCount;
            for (int i = 0; i < original.subMeshCount; i++)
                Mesh.SetIndices(original.GetIndices(i), original.GetTopology(i), i, false);
            Mesh.bounds = original.bounds;

            _go = new GameObject("AGES flesh render") { hideFlags = HideFlags.HideAndDontSave, layer = source.gameObject.layer };
            _go.transform.SetParent(source.transform, false);
            _go.AddComponent<MeshFilter>().sharedMesh = Mesh;
            Renderer = _go.AddComponent<MeshRenderer>();
            Renderer.sharedMaterials = source.sharedMaterials;
            Renderer.shadowCastingMode = source.shadowCastingMode;
            Renderer.receiveShadows = source.receiveShadows;
            Renderer.renderingLayerMask = source.renderingLayerMask;
            source.forceRenderingOff = true;
        }

        public void Upload(NativeArray<FleshVertex> vertices, int offset) =>
            Mesh.SetVertexBufferData(vertices, offset, 0, VertexCount, 0);

        public void Dispose()
        {
            if (_source) _source.forceRenderingOff = _wasOff;
            Destroy(_go);
            Destroy(Mesh);
            _go = null;
        }

        static void Destroy(Object o)
        {
            if (!o) return;
            if (Application.isPlaying) Object.Destroy(o);
            else Object.DestroyImmediate(o);
        }
    }
}
