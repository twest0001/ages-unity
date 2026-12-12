// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>Calls the native cook (ages_cloth asset_cook / binding_cook) on an AgesClothAsset's data.</summary>
    public static unsafe class ClothCook
    {
        /// <summary>Pins managed arrays for the length of one native call.</summary>
        sealed class Pins : IDisposable
        {
            readonly List<GCHandle> _handles = new List<GCHandle>();

            public void* Pin(Array array)
            {
                var h = GCHandle.Alloc(array, GCHandleType.Pinned);
                _handles.Add(h);
                return (void*)h.AddrOfPinnedObject();
            }

            public AgesCview View<T>(T[] array) where T : unmanaged =>
                array == null || array.Length == 0
                    ? default
                    : new AgesCview { data = Pin(array), count = (ulong)array.Length, stride = (uint)sizeof(T) };

            public void Dispose()
            {
                foreach (var h in _handles) h.Free();
                _handles.Clear();
            }
        }

        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        public static AgesTransform Transform(Matrix4x4 m)
        {
            float3 x = new float3(m.m00, m.m10, m.m20), y = new float3(m.m01, m.m11, m.m21), z = new float3(m.m02, m.m12, m.m22);
            float3 s = new float3(math.length(x), math.length(y), math.length(z));
            if (math.dot(math.cross(x, y), z) < 0) s.x = -s.x; // mirrored
            var q = quaternion.LookRotationSafe(s.z != 0 ? z / s.z : new float3(0, 0, 1), s.y != 0 ? y / s.y : new float3(0, 1, 0));
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.value.x, y = q.value.y, z = q.value.z, w = q.value.w },
                pos = new AgesVec3 { x = m.m03, y = m.m13, z = m.m23 },
                scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
            };
        }

        static AgesClothInfluence[] Influences(byte[] counts, ushort[] bones, float[] weights, int vertexCount)
        {
            if (counts.Length != vertexCount) throw new ArgumentException($"influences cover {counts.Length} of {vertexCount} vertices");
            var result = new AgesClothInfluence[vertexCount];
            int at = 0;
            for (int v = 0; v < vertexCount; v++)
            {
                int n = counts[v];
                if (n > AgesClothH.AGES_CLOTH_MAX_INFLUENCES || at + n > bones.Length || at + n > weights.Length)
                    throw new ArgumentException($"bad influence list at vertex {v}");
                fixed (AgesClothInfluence* r = &result[v])
                {
                    for (int k = 0; k < n; k++)
                    {
                        r->bones[k] = bones[at + k];
                        r->weights[k] = weights[at + k];
                    }
                    r->count = (uint)n;
                }
                at += n;
            }
            return result;
        }

        static AgesVec3[] Vecs(Vector3[] v)
        {
            var result = new AgesVec3[v.Length];
            for (int i = 0; i < v.Length; i++) result[i] = Vec(v[i]);
            return result;
        }

        static uint[] Indices(int[] triangles)
        {
            var result = new uint[triangles.Length];
            for (int i = 0; i < triangles.Length; i++) result[i] = (uint)triangles[i];
            return result;
        }

        /// <summary>The CLTH blob of an asset's sim LODs, bones and default config.</summary>
        public static byte[] Asset(AgesClothAsset asset)
        {
            if (asset.lods.Count == 0) throw new ArgumentException("the asset has no sim LOD");
            if (asset.lods.Count > AgesClothH.AGES_CLOTH_MAX_LODS) throw new ArgumentException("too many sim LODs");
            if (asset.boneNames.Length == 0 || asset.bindPoses.Length != asset.boneNames.Length)
                throw new ArgumentException("bone names and bind poses do not match");
            var handle = ClothSystem.Open();

            var config = ClothSystem.DefaultConfig();
            if (asset.defaultSettings) asset.defaultSettings.Apply(ref config);

            using (var pins = new Pins())
            {
                var lods = new AgesClothLodDesc[asset.lods.Count];
                for (int l = 0; l < lods.Length; l++)
                {
                    var src = asset.lods[l];
                    var maps = new List<AgesClothWeightMapDesc>();
                    foreach (var m in src.maps)
                    {
                        if (m.values.Length != src.VertexCount) throw new ArgumentException($"LOD {l}: weight map {m.target} has the wrong size");
                        maps.Add(new AgesClothWeightMapDesc { target = m.target, values = pins.View(m.values) });
                    }
                    var self = new uint[src.selfCollisionVertices.Length];
                    for (int i = 0; i < self.Length; i++) self[i] = (uint)src.selfCollisionVertices[i];
                    lods[l] = new AgesClothLodDesc
                    {
                        size = (uint)sizeof(AgesClothLodDesc),
                        version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                        positions = pins.View(Vecs(src.positions)),
                        normals = pins.View(Vecs(src.normals)),
                        indices = pins.View(Indices(src.triangles)),
                        influences = pins.View(Influences(src.influenceCounts, src.influenceBones, src.influenceWeights, src.VertexCount)),
                        weight_maps = pins.View(maps.ToArray()),
                        self_collision_vertices = pins.View(self),
                    };
                }
                var names = new uint[asset.boneNames.Length];
                var poses = new AgesTransform[names.Length];
                for (int i = 0; i < names.Length; i++)
                {
                    names[i] = AgesCore.NameId(asset.boneNames[i]);
                    poses[i] = Transform(asset.bindPoses[i]);
                }
                byte[] name = AgesCore.Utf8(asset.name);
                var desc = new AgesClothAssetCookDesc
                {
                    size = (uint)sizeof(AgesClothAssetCookDesc),
                    version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                    lods = (AgesClothLodDesc*)pins.Pin(lods),
                    lod_count = (uint)lods.Length,
                    flags = (asset.lodTransitions ? 0u : AgesClothH.AGES_CLOTH_COOK_NO_LOD_TRANSITIONS) |
                            (asset.smoothLodTransitions ? AgesClothH.AGES_CLOTH_COOK_SMOOTH_TRANSITIONS : 0u) |
                            (asset.multipleInfluenceLodTransitions ? AgesClothH.AGES_CLOTH_COOK_MULTIPLE_INFLUENCES : 0u),
                    bone_name_ids = (uint*)pins.Pin(names),
                    bone_count = (uint)names.Length,
                    reference_bone = (uint)Mathf.Clamp(asset.referenceBone, 0, names.Length - 1),
                    bind_poses = (AgesTransform*)pins.Pin(poses),
                    config = &config,
                    name = (byte*)pins.Pin(name),
                };
                return ClothSystem.CollectOutput("cloth asset_cook", w =>
                {
                    var d = desc;
                    return handle.Api.asset_cook(handle.Context, &d, w);
                });
            }
        }

        /// <summary>The CRBD blob embedding the asset's render vertices into one sim LOD.</summary>
        public static byte[] Binding(AgesClothAsset asset, byte[] assetBlob, int lod)
        {
            var render = asset.render;
            if (render.VertexCount == 0) throw new ArgumentException("the asset has no render vertices");
            var handle = ClothSystem.Open();
            var indices = new List<int>();
            foreach (var part in render.parts) indices.AddRange(part.indices);

            var tangents = new AgesClothVec4[render.tangents.Length];
            for (int i = 0; i < tangents.Length; i++)
            {
                var t = render.tangents[i];
                tangents[i] = new AgesClothVec4 { x = t.x, y = t.y, z = t.z, w = t.w };
            }

            using (var pins = new Pins())
            {
                var desc = new AgesClothBindingCookDesc
                {
                    size = (uint)sizeof(AgesClothBindingCookDesc),
                    version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                    asset_blob = pins.Pin(assetBlob),
                    asset_blob_size = (ulong)assetBlob.Length,
                    lod = (uint)lod,
                    flags = (asset.multipleInfluences ? AgesClothH.AGES_CLOTH_BIND_MULTIPLE_INFLUENCES : 0u) |
                            (asset.smoothTransitions ? AgesClothH.AGES_CLOTH_BIND_SMOOTH_TRANSITIONS : 0u),
                    positions = pins.View(Vecs(render.positions)),
                    normals = pins.View(Vecs(render.normals)),
                    tangents = pins.View(tangents),
                    indices = pins.View(Indices(indices.ToArray())),
                    influences = render.influenceCounts.Length == 0
                        ? default
                        : pins.View(Influences(render.influenceCounts, render.influenceBones, render.influenceWeights, render.VertexCount)),
                    kernel_max_distance = asset.kernelMaxDistance,
                };
                return ClothSystem.CollectOutput("cloth binding_cook", w =>
                {
                    var d = desc;
                    return handle.Api.binding_cook(handle.Context, &d, w);
                });
            }
        }
    }
}
