// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Cloth
{
    /// <summary>
    /// The 1.0 render path: the skinned renderer stops drawing the cloth submeshes (its bones
    /// keep animating) and a MeshRenderer in the same transform draws a dynamic copy whose
    /// positions, normals and tangents deform_range writes every frame.
    /// </summary>
    sealed class ClothRenderCopy : IDisposable
    {
        readonly SkinnedMeshRenderer _source;
        readonly bool _wasOff;
        readonly Mesh _originalMesh;
        Mesh _trimmed;
        GameObject _go;
        public readonly Mesh Mesh;
        public readonly MeshRenderer Renderer;
        public readonly int VertexCount;

        public ClothRenderCopy(SkinnedMeshRenderer source, ClothRenderData data)
        {
            _source = source;
            _wasOff = source.forceRenderingOff;
            _originalMesh = source.sharedMesh;
            VertexCount = data.VertexCount;

            Mesh = new Mesh { name = _originalMesh ? _originalMesh.name + " (AGES cloth)" : "AGES cloth", hideFlags = HideFlags.DontSave };
            Mesh.MarkDynamic();
            Build(data);

            _go = new GameObject("AGES cloth render") { hideFlags = HideFlags.HideAndDontSave, layer = source.gameObject.layer };
            _go.transform.SetParent(source.transform, false);
            _go.AddComponent<MeshFilter>().sharedMesh = Mesh;
            Renderer = _go.AddComponent<MeshRenderer>();
            var materials = source.sharedMaterials;
            var used = new Material[data.parts.Count];
            for (int i = 0; i < used.Length; i++)
                used[i] = materials.Length == 0 ? null : materials[Mathf.Min(data.parts[i].sourceSubmesh, materials.Length - 1)];
            Renderer.sharedMaterials = used;
            Renderer.shadowCastingMode = source.shadowCastingMode;
            Renderer.receiveShadows = source.receiveShadows;
            Renderer.lightProbeUsage = source.lightProbeUsage;
            Renderer.reflectionProbeUsage = source.reflectionProbeUsage;
            Renderer.renderingLayerMask = source.renderingLayerMask;

            if (!data.partial) source.forceRenderingOff = true;
            else if (_originalMesh)
            {
                _trimmed = Object.Instantiate(_originalMesh);
                _trimmed.hideFlags = HideFlags.DontSave;
                foreach (var part in data.parts)
                    if (part.sourceSubmesh < _trimmed.subMeshCount)
                        _trimmed.SetTriangles(Array.Empty<int>(), part.sourceSubmesh, false);
                source.sharedMesh = _trimmed;
            }
        }

        void Build(ClothRenderData data)
        {
            int n = data.VertexCount;
            bool colors = data.colors.Length == n, uv0 = data.uv0.Length == n, uv1 = data.uv1.Length == n;
            var layout = new System.Collections.Generic.List<VertexAttributeDescriptor>
            {
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3, 0),
                new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4, 0),
            };
            int stride = 0;
            if (colors)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.UNorm8, 4, 1));
                stride += 4;
            }
            if (uv0)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 4, 1));
                stride += 16;
            }
            if (uv1)
            {
                layout.Add(new VertexAttributeDescriptor(VertexAttribute.TexCoord1, VertexAttributeFormat.Float32, 4, 1));
                stride += 16;
            }
            Mesh.SetVertexBufferParams(n, layout.ToArray());

            using (var stream0 = new NativeArray<ClothVertex>(n, Allocator.Temp))
            {
                var s0 = stream0;
                for (int i = 0; i < n; i++) s0[i] = Rest(data, i);
                Mesh.SetVertexBufferData(s0, 0, 0, n, 0);
            }
            if (stride > 0)
            {
                using (var stream1 = new NativeArray<byte>(n * stride, Allocator.Temp))
                {
                    unsafe
                    {
                        byte* p = (byte*)stream1.GetUnsafePtr();
                        for (int i = 0; i < n; i++)
                        {
                            if (colors) { *(Color32*)p = data.colors[i]; p += 4; }
                            if (uv0) { *(Vector4*)p = data.uv0[i]; p += 16; }
                            if (uv1) { *(Vector4*)p = data.uv1[i]; p += 16; }
                        }
                    }
                    Mesh.SetVertexBufferData(stream1, 0, 0, stream1.Length, 1);
                }
            }

            Mesh.indexFormat = n > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16;
            Mesh.subMeshCount = data.parts.Count;
            for (int i = 0; i < data.parts.Count; i++) Mesh.SetTriangles(data.parts[i].indices, i, false);
            var bounds = new Bounds(n > 0 ? data.positions[0] : Vector3.zero, Vector3.zero);
            foreach (var p in data.positions) bounds.Encapsulate(p);
            Mesh.bounds = bounds;
        }

        public static ClothVertex Rest(ClothRenderData data, int i) => new ClothVertex
        {
            position = data.positions[i],
            normal = i < data.normals.Length ? data.normals[i] : Vector3.up,
            tangent = data.tangents.Length > i ? data.tangents[i] : new Vector4(1, 0, 0, 1),
        };

        public void Upload(NativeArray<ClothVertex> vertices, int offset)
        {
            Mesh.SetVertexBufferData(vertices, offset, 0, VertexCount, 0,
                MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices);
        }

        public void Dispose()
        {
            if (_source)
            {
                _source.forceRenderingOff = _wasOff;
                if (_trimmed && _source.sharedMesh == _trimmed) _source.sharedMesh = _originalMesh;
            }
            Destroy(_go);
            Destroy(Mesh);
            Destroy(_trimmed);
            _go = null;
            _trimmed = null;
        }

        static void Destroy(Object o)
        {
            if (!o) return;
            if (Application.isPlaying) Object.Destroy(o);
            else Object.DestroyImmediate(o);
        }
    }
}
