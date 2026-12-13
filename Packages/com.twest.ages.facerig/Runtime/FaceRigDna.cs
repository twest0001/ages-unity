// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>Runs a native call that writes a blob through an ages_writer and returns the bytes.</summary>
    static unsafe class BlobWriter
    {
        public delegate int Call(AgesWriter* writer);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        public static byte[] Run(Call call, string what)
        {
            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                int r = call(&writer);
                AgesHost.DrainLog();
                AgesCore.Check(r, what);
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }
    }

    /// <summary>What <see cref="FaceRigDna.Cook"/> keeps of a .dna file.</summary>
    [Serializable]
    public struct DnaCookOptions
    {
        [Tooltip("The file's level of detail that becomes level 0. Higher is cheaper.")]
        public int firstLod;
        [Tooltip("How many levels of detail to keep from the first one. 0 keeps all.")]
        public int lodLimit;
        [Tooltip("Leave out the bones: the rig then drives blend shapes and maps only.")]
        public bool skipJoints;
        [Tooltip("Leave out the blend shape channels.")]
        public bool skipBlendShapes;
        [Tooltip("Leave out the animated (wrinkle) maps.")]
        public bool skipAnimatedMaps;
    }

    /// <summary>One mesh of a .dna file in Unity space and metres (see dna_mesh_read).</summary>
    public sealed class DnaMesh
    {
        public string name;
        /// <summary>Most detailed level of detail that lists the mesh.</summary>
        public int lod;
        public bool skinned;
        public Vector3[] positions, normals;
        public Vector2[] uvs;
        public int[] triangles;
        /// <summary>Four joints per vertex (file joint indices), strongest first, and their weights.</summary>
        public ushort[] boneIndices;
        public float[] boneWeights;
        /// <summary>Per target: its blend shape channel and how many deltas it has (back to back).</summary>
        public ushort[] targetChannels;
        public int[] targetDeltaCounts;
        public int[] deltaVertices;
        public Vector3[] deltas;
    }

    /// <summary>
    /// The .dna file format (binary, versions 2.1 to 2.8): cooking a face rig from it,
    /// reading its meshes, and blending cooked rigs of the same layout.
    /// </summary>
    public static unsafe class FaceRigDna
    {
        /// <summary>True when the loaded library reads .dna meshes and blends rigs (API minor 1).</summary>
        public static bool HasGeometry
        {
            get
            {
                var api = AgesFacerigLibrary.Handle.Api;
                return api.version >= 1 && api.dna_mesh_read != null && api.rig_blend != null;
            }
        }

        static void RequireGeometry()
        {
            if (!HasGeometry) throw new InvalidOperationException("the loaded ages_facerig library is too old for .dna meshes; update the package");
        }

        /// <summary>Cooks a rig blob from the bytes of a .dna file. Throws AgesException for a bad file.</summary>
        public static byte[] Cook(byte[] dna, DnaCookOptions options = default)
        {
            if (dna == null || dna.Length == 0) throw new ArgumentException("empty .dna file", nameof(dna));
            var handle = AgesFacerigLibrary.Handle;
            var opts = new AgesFacerigDnaOptions
            {
                size = (uint)sizeof(AgesFacerigDnaOptions),
                version = AgesFacerigH.AGES_FACERIG_DNA_OPTIONS_VERSION,
                first_lod = (uint)Math.Max(0, options.firstLod),
                lod_limit = (uint)Math.Max(0, options.lodLimit),
                flags = (options.skipJoints ? AgesFacerigH.AGES_FACERIG_DNA_SKIP_JOINTS : 0u)
                    | (options.skipBlendShapes ? AgesFacerigH.AGES_FACERIG_DNA_SKIP_BLEND_SHAPES : 0u)
                    | (options.skipAnimatedMaps ? AgesFacerigH.AGES_FACERIG_DNA_SKIP_ANIM_MAPS : 0u),
            };
            return BlobWriter.Run(w =>
            {
                var o = opts; // a captured local has no fixed address
                fixed (byte* p = dna)
                    return handle.Api.dna_cook(handle.Context, p, (ulong)dna.Length, &o, w);
            }, ".dna import");
        }

        /// <summary>Counts of one mesh; <c>mesh_count</c> is the file's mesh count.</summary>
        public static AgesFacerigDnaMeshInfo MeshInfo(byte[] dna, int mesh)
        {
            RequireGeometry();
            var handle = AgesFacerigLibrary.Handle;
            var info = new AgesFacerigDnaMeshInfo { size = (uint)sizeof(AgesFacerigDnaMeshInfo), version = AgesFacerigH.AGES_FACERIG_DNA_MESH_VERSION };
            int r;
            fixed (byte* p = dna)
                r = handle.Api.dna_mesh_info(handle.Context, p, (ulong)dna.Length, (uint)mesh, &info);
            AgesHost.DrainLog();
            AgesCore.Check(r, ".dna mesh info");
            return info;
        }

        /// <summary>The number of meshes in the file (0 when it has no geometry).</summary>
        public static int MeshCount(byte[] dna)
        {
            RequireGeometry();
            var handle = AgesFacerigLibrary.Handle;
            var info = new AgesFacerigDnaMeshInfo { size = (uint)sizeof(AgesFacerigDnaMeshInfo), version = AgesFacerigH.AGES_FACERIG_DNA_MESH_VERSION };
            int r;
            fixed (byte* p = dna)
                r = handle.Api.dna_mesh_info(handle.Context, p, (ulong)dna.Length, 0, &info);
            AgesHost.DrainLog();
            if (r == AgesAbiH.AGES_ERR_NOT_FOUND) return 0;
            AgesCore.Check(r, ".dna mesh info");
            return (int)info.mesh_count;
        }

        /// <summary>Reads one mesh. <paramref name="targets"/> false leaves the blend shape deltas out.</summary>
        public static DnaMesh ReadMesh(byte[] dna, int mesh, bool targets = true)
        {
            var info = MeshInfo(dna, mesh);
            var handle = AgesFacerigLibrary.Handle;
            int v = (int)info.vertex_count, t = targets ? (int)info.target_count : 0, d = targets ? (int)info.delta_count : 0;
            var result = new DnaMesh
            {
                name = AgesCore.FromUtf8(info.name, 64),
                lod = (int)info.lod,
                skinned = info.skinned != 0,
                positions = new Vector3[v],
                normals = new Vector3[v],
                uvs = new Vector2[v],
                triangles = new int[checked((int)info.triangle_count * 3)],
                boneIndices = new ushort[info.skinned != 0 ? v * 4 : 0],
                boneWeights = new float[info.skinned != 0 ? v * 4 : 0],
                targetChannels = new ushort[t],
                targetDeltaCounts = new int[t],
                deltaVertices = new int[d],
                deltas = new Vector3[d],
            };
            int r;
            fixed (byte* p = dna)
            fixed (Vector3* pos = result.positions)
            fixed (Vector3* nrm = result.normals)
            fixed (Vector2* uv = result.uvs)
            fixed (int* tri = result.triangles)
            fixed (ushort* bi = result.boneIndices)
            fixed (float* bw = result.boneWeights)
            fixed (ushort* tc = result.targetChannels)
            fixed (int* tdc = result.targetDeltaCounts)
            fixed (int* dv = result.deltaVertices)
            fixed (Vector3* dd = result.deltas)
            {
                var desc = new AgesFacerigDnaMesh
                {
                    size = (uint)sizeof(AgesFacerigDnaMesh),
                    version = AgesFacerigH.AGES_FACERIG_DNA_MESH_VERSION,
                    vertex_count = info.vertex_count,
                    triangle_count = info.triangle_count,
                    target_count = (uint)t,
                    delta_count = (uint)d,
                    positions = (float*)pos,
                    normals = (float*)nrm,
                    uvs = (float*)uv,
                    triangles = (uint*)tri,
                    bone_indices = info.skinned != 0 ? bi : null,
                    bone_weights = info.skinned != 0 ? bw : null,
                    target_channels = t > 0 ? tc : null,
                    target_delta_counts = t > 0 ? (uint*)tdc : null,
                    delta_vertices = d > 0 ? (uint*)dv : null,
                    deltas = d > 0 ? (float*)dd : null,
                };
                if (!targets) { desc.target_count = info.target_count; desc.delta_count = info.delta_count; }
                r = handle.Api.dna_mesh_read(handle.Context, p, (ulong)dna.Length, (uint)mesh, &desc);
            }
            AgesHost.DrainLog();
            AgesCore.Check(r, ".dna mesh read");
            return result;
        }

        /// <summary>
        /// The weighted average of cooked rigs that differ only in their numbers (same
        /// file layout: several heads of one family). Weights are normalized. Throws
        /// AgesException (invalid argument) when the rigs differ in layout.
        /// </summary>
        public static byte[] Blend(FaceRigAsset[] rigs, float[] weights)
        {
            if (rigs == null || weights == null || rigs.Length == 0 || rigs.Length != weights.Length)
                throw new ArgumentException("one weight per rig, at least one rig");
            RequireGeometry();
            var handle = AgesFacerigLibrary.Handle;
            var ids = new ulong[rigs.Length];
            for (int i = 0; i < rigs.Length; i++)
            {
                if (rigs[i] == null || !rigs[i].IsCooked) throw new ArgumentException($"rig {i} is not cooked");
                ids[i] = rigs[i].Register();
            }
            handle.Complete();
            return BlobWriter.Run(w =>
            {
                fixed (ulong* pi = ids)
                fixed (float* pw = weights)
                    return handle.Api.rig_blend(handle.Context, pi, pw, (uint)ids.Length, w);
            }, "face rig blend");
        }
    }
}
