// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Custom
{
    /// <summary>Turns a finished native build into Unity meshes and textures. Main thread only.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the shared fallback material and texture cache live as long as the library
    static unsafe class CustomBuildReader
    {
        /// <summary>Textures are shared between characters by the hash of their pixels.</summary>
        sealed class Shared { public Texture2D texture; public int users; }
        static readonly Dictionary<(ulong hash, bool linear), Shared> s_Textures = new Dictionary<(ulong, bool), Shared>();

        public static Texture2D AcquireTexture(AgesCustomBuild build, uint image, bool linear, out (ulong, bool) key)
        {
            var h = CustomLibrary.Handle;
            var info = new AgesCustomImageInfo
            {
                size = (uint)sizeof(AgesCustomImageInfo), version = AgesCustomH.AGES_CUSTOM_IMAGE_INFO_VERSION,
            };
            AgesCore.Check(h.Api.image_info(h.Context, build, image, &info), "ages_custom image_info");
            key = (info.content_hash, linear);
            if (s_Textures.TryGetValue(key, out var shared) && shared.texture != null)
            {
                shared.users++;
                return shared.texture;
            }

            var texture = new Texture2D((int)info.width, (int)info.height, Format(info.format), (int)info.mip_count, linear)
            {
                hideFlags = HideFlags.DontSave,
                name = $"custom-{info.content_hash:x16}",
            };
            var raw = texture.GetRawTextureData<byte>();
            if ((ulong)raw.Length < info.byte_size)
            {
                Destroy(texture);
                throw new InvalidOperationException($"a {info.width}x{info.height} image needs {info.byte_size} bytes, Unity's texture holds {raw.Length}");
            }
            var buffer = new AgesBuffer { data = raw.GetUnsafePtr(), size = (ulong)raw.Length };
            AgesCore.Check(h.Api.image_copy(h.Context, build, image, &buffer), "ages_custom image_copy");
            texture.Apply(false, true);
            s_Textures[key] = new Shared { texture = texture, users = 1 };
            return texture;
        }

        public static void ReleaseTexture((ulong, bool) key)
        {
            if (!s_Textures.TryGetValue(key, out var shared) || --shared.users > 0) return;
            Destroy(shared.texture);
            s_Textures.Remove(key);
        }

        static TextureFormat Format(int format)
        {
            switch (format)
            {
                case AgesCustomH.AGES_CUSTOM_FORMAT_L8: return TextureFormat.R8;
                case AgesCustomH.AGES_CUSTOM_FORMAT_RG8: return TextureFormat.RG16;
                case AgesCustomH.AGES_CUSTOM_FORMAT_RGB8: return TextureFormat.RGB24;
                case AgesCustomH.AGES_CUSTOM_FORMAT_RGBA8: return TextureFormat.RGBA32;
                case AgesCustomH.AGES_CUSTOM_FORMAT_BC1: return TextureFormat.DXT1;
                case AgesCustomH.AGES_CUSTOM_FORMAT_BC3: return TextureFormat.DXT5;
                case AgesCustomH.AGES_CUSTOM_FORMAT_BC4: return TextureFormat.BC4;
                case AgesCustomH.AGES_CUSTOM_FORMAT_BC5: return TextureFormat.BC5;
                default: throw new InvalidOperationException($"unknown image format {format}");
            }
        }

        public static void Destroy(UnityEngine.Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }

        public static AgesCustomBone[] Bones(AgesCustomBuild build, uint component, uint count)
        {
            var bones = new AgesCustomBone[count];
            if (count == 0) return bones;
            var h = CustomLibrary.Handle;
            fixed (AgesCustomBone* p = bones)
            {
                var view = new AgesView { data = p, count = count, stride = (uint)sizeof(AgesCustomBone) };
                AgesCore.Check(h.Api.bones_copy(h.Context, build, component, &view), "ages_custom bones_copy");
            }
            return bones;
        }

        static AgesView View<T>(NativeArray<T> a) where T : unmanaged =>
            a.IsCreated && a.Length > 0
                ? new AgesView { data = a.GetUnsafePtr(), count = (ulong)a.Length, stride = (uint)sizeof(T) }
                : default;

        public static Mesh Mesh(AgesCustomBuild build, uint component, uint lod, in AgesCustomLodInfo info, Matrix4x4[] bindposes)
        {
            var h = CustomLibrary.Handle;
            int vertices = (int)info.vertex_count, indices = (int)info.index_count;
            int influences = (int)info.influences;
            uint attributes = info.attributes; // a local function cannot capture an `in` parameter
            bool Has(uint flag) => (attributes & flag) != 0;

            using var positions = new NativeArray<float3>(vertices, Allocator.Temp);
            using var normals = new NativeArray<float3>(Has(AgesCustomH.AGES_CUSTOM_MESH_NORMALS) ? vertices : 0, Allocator.Temp);
            using var tangents = new NativeArray<float4>(Has(AgesCustomH.AGES_CUSTOM_MESH_TANGENTS) ? vertices : 0, Allocator.Temp);
            using var colors = new NativeArray<float4>(Has(AgesCustomH.AGES_CUSTOM_MESH_COLORS) ? vertices : 0, Allocator.Temp);
            int uvCount = (int)info.uv_count;
            using var uv0 = new NativeArray<float2>(uvCount > 0 ? vertices : 0, Allocator.Temp);
            using var uv1 = new NativeArray<float2>(uvCount > 1 ? vertices : 0, Allocator.Temp);
            using var uv2 = new NativeArray<float2>(uvCount > 2 ? vertices : 0, Allocator.Temp);
            using var uv3 = new NativeArray<float2>(uvCount > 3 ? vertices : 0, Allocator.Temp);
            bool skinned = Has(AgesCustomH.AGES_CUSTOM_MESH_SKIN) && influences > 0;
            using var boneIndices = new NativeArray<ushort>(skinned ? vertices * influences : 0, Allocator.Temp);
            using var boneWeights = new NativeArray<float>(skinned ? vertices * influences : 0, Allocator.Temp);
            using var triangles = new NativeArray<uint>(indices, Allocator.Temp);

            var o = new AgesCustomMeshOut
            {
                size = (uint)sizeof(AgesCustomMeshOut), version = AgesCustomH.AGES_CUSTOM_MESH_OUT_VERSION,
                positions = View(positions), normals = View(normals), tangents = View(tangents), colors = View(colors),
                uvs_0 = View(uv0), uvs_1 = View(uv1), uvs_2 = View(uv2), uvs_3 = View(uv3),
                bone_indices = View(boneIndices), bone_weights = View(boneWeights), indices = View(triangles),
            };
            AgesCore.Check(h.Api.mesh_copy(h.Context, build, component, lod, &o), "ages_custom mesh_copy");

            var mesh = new Mesh { hideFlags = HideFlags.DontSave, indexFormat = vertices > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16 };
            mesh.SetVertices(positions);
            if (normals.Length > 0) mesh.SetNormals(normals);
            if (tangents.Length > 0) mesh.SetTangents(tangents.Reinterpret<Vector4>());
            if (colors.Length > 0) mesh.SetColors(colors.Reinterpret<Color>());
            if (uv0.Length > 0) mesh.SetUVs(0, uv0);
            if (uv1.Length > 0) mesh.SetUVs(1, uv1);
            if (uv2.Length > 0) mesh.SetUVs(2, uv2);
            if (uv3.Length > 0) mesh.SetUVs(3, uv3);

            mesh.subMeshCount = (int)info.surface_count;
            for (uint s = 0; s < info.surface_count; s++)
            {
                var surface = Surface(build, component, lod, s);
                var part = triangles.GetSubArray((int)surface.first_index, (int)surface.index_count).Reinterpret<int>();
                mesh.SetIndices(part, MeshTopology.Triangles, (int)s, false);
            }

            if (skinned) SetBoneWeights(mesh, boneIndices, boneWeights, influences, vertices);
            if (skinned && bindposes != null) mesh.bindposes = bindposes;
            mesh.RecalculateBounds();
            return mesh;
        }

        /// <summary>Unity wants each vertex's influences largest first, without the zero ones.</summary>
        static void SetBoneWeights(Mesh mesh, NativeArray<ushort> bones, NativeArray<float> weights, int influences, int vertices)
        {
            using var perVertex = new NativeArray<byte>(vertices, Allocator.Temp);
            using var all = new NativeList<BoneWeight1>(vertices * influences, Allocator.Temp);
            var sorted = new BoneWeight1[influences];
            var counts = perVertex;
            for (int v = 0; v < vertices; v++)
            {
                int n = 0;
                for (int i = 0; i < influences; i++)
                {
                    float w = weights[v * influences + i];
                    if (!(w > 0f)) continue;
                    int at = n++;
                    for (; at > 0 && sorted[at - 1].weight < w; at--) sorted[at] = sorted[at - 1];
                    sorted[at] = new BoneWeight1 { boneIndex = bones[v * influences + i], weight = w };
                }
                if (n == 0) sorted[n++] = new BoneWeight1 { boneIndex = bones[v * influences], weight = 1f };
                counts[v] = (byte)n;
                for (int i = 0; i < n; i++) all.Add(sorted[i]);
            }
            mesh.SetBoneWeights(perVertex, all.AsArray());
        }

        public static AgesCustomSurfaceInfo Surface(AgesCustomBuild build, uint component, uint lod, uint surface)
        {
            var h = CustomLibrary.Handle;
            var info = new AgesCustomSurfaceInfo
            {
                size = (uint)sizeof(AgesCustomSurfaceInfo), version = AgesCustomH.AGES_CUSTOM_SURFACE_INFO_VERSION,
            };
            AgesCore.Check(h.Api.surface_info(h.Context, build, component, lod, surface, &info), "ages_custom surface_info");
            return info;
        }

        public static AgesCustomSurfaceValue[] Values(AgesCustomBuild build, uint component, uint lod, uint surface, uint count)
        {
            var values = new AgesCustomSurfaceValue[count];
            if (count == 0) return values;
            var h = CustomLibrary.Handle;
            fixed (AgesCustomSurfaceValue* p = values)
            {
                var view = new AgesView { data = p, count = count, stride = (uint)sizeof(AgesCustomSurfaceValue) };
                AgesCore.Check(h.Api.surface_values_copy(h.Context, build, component, lod, surface, &view), "ages_custom surface_values_copy");
            }
            return values;
        }
    }
}
