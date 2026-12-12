// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// Turns Unity meshes and terrain into the library's cooked blobs. The cook
    /// functions are deterministic and callable from any thread.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class PhysCooker
    {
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

        delegate int CookCall(AgesWriter* writer);

        static byte[] Collect(string what, CookCall cook)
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
                AgesCore.Check(cook(&writer), what);
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        public static byte[] CookConvexPoints(Vector3[] points, float margin = -1f, bool noSimplify = false)
        {
            PhysSystem.Open();
            if (points == null || points.Length < 4) throw new ArgumentException("A convex hull needs at least 4 points.");
            fixed (Vector3* p = points)
            {
                var desc = new AgesPhysConvexCookDesc
                {
                    size = (uint)sizeof(AgesPhysConvexCookDesc),
                    version = AgesPhysH.AGES_PHYS_CONVEX_COOK_DESC_VERSION,
                    points = new AgesCview { data = p, count = (ulong)points.Length, stride = (uint)sizeof(Vector3) },
                    margin = margin,
                    flags = noSimplify ? AgesPhysH.AGES_PHYS_COOK_NO_SIMPLIFY : 0u,
                };
                var d = &desc;
                return Collect("convex_cook", w => PhysSystem.Api.convex_cook(PhysSystem.Context, d, w));
            }
        }

        public static byte[] CookConvex(Mesh mesh, float margin = -1f, bool noSimplify = false)
        {
            if (mesh == null) throw new ArgumentException("No mesh assigned.");
            return CookConvexPoints(mesh.vertices, margin, noSimplify);
        }

        /// <summary>Submesh index becomes the face material index.</summary>
        public static byte[] CookMesh(Mesh mesh)
        {
            if (mesh == null) throw new ArgumentException("No mesh assigned.");
            var points = mesh.vertices;
            var indices = new List<int>();
            var materials = new List<ushort>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                var tris = mesh.GetTriangles(s);
                indices.AddRange(tris);
                for (int t = 0; t < tris.Length / 3; t++) materials.Add((ushort)s);
            }
            return CookTriangles(points, indices.ToArray(), mesh.subMeshCount > 1 ? materials.ToArray() : null);
        }

        public static byte[] CookTriangles(Vector3[] points, int[] indices, ushort[] faceMaterials = null)
        {
            PhysSystem.Open();
            if (points == null || points.Length < 3 || indices == null || indices.Length < 3)
                throw new ArgumentException("A triangle mesh needs at least one triangle (is the mesh readable?).");
            fixed (Vector3* p = points)
            fixed (int* i = indices)
            fixed (ushort* m = faceMaterials)
            {
                var desc = new AgesPhysMeshCookDesc
                {
                    size = (uint)sizeof(AgesPhysMeshCookDesc),
                    version = AgesPhysH.AGES_PHYS_MESH_COOK_DESC_VERSION,
                    points = new AgesCview { data = p, count = (ulong)points.Length, stride = (uint)sizeof(Vector3) },
                    indices = new AgesCview { data = i, count = (ulong)indices.Length, stride = sizeof(int) },
                };
                if (faceMaterials != null)
                    desc.face_materials = new AgesCview { data = m, count = (ulong)faceMaterials.Length, stride = sizeof(ushort) };
                var d = &desc;
                return Collect("mesh_cook", w => PhysSystem.Api.mesh_cook(PhysSystem.Context, d, w));
            }
        }

        /// <summary>
        /// Terrain heights, holes and dominant layers as a height field. Columns are
        /// stored reversed: ShapeBuilder.HeightField mirrors the shape back, which makes
        /// each cell split along the same diagonal as Unity's terrain.
        /// </summary>
        public static byte[] CookTerrain(TerrainData terrain)
        {
            if (terrain == null) throw new ArgumentException("No TerrainData assigned.");
            int res = terrain.heightmapResolution;
            var size = terrain.size;
            var normalized = terrain.GetHeights(0, 0, res, res); // [z, x]
            var heights = new float[res * res];
            for (int z = 0; z < res; z++)
                for (int x = 0; x < res; x++)
                    heights[z * res + x] = normalized[z, res - 1 - x] * size.y;

            int cells = res - 1;
            var materials = new byte[cells * cells];
            bool anyMaterial = false;
            if (terrain.holesResolution == cells)
            {
                var holes = terrain.GetHoles(0, 0, cells, cells); // [z, x], false = hole
                for (int z = 0; z < cells; z++)
                    for (int x = 0; x < cells; x++)
                        if (!holes[z, cells - 1 - x])
                        {
                            materials[z * cells + x] = (byte)AgesPhysH.AGES_PHYS_HEIGHTFIELD_HOLE;
                            anyMaterial = true;
                        }
            }
            int layers = terrain.terrainLayers != null ? terrain.terrainLayers.Length : 0;
            if (layers > 1)
            {
                int w = terrain.alphamapWidth, h = terrain.alphamapHeight;
                var alpha = terrain.GetAlphamaps(0, 0, w, h); // [z, x, layer]
                for (int z = 0; z < cells; z++)
                    for (int x = 0; x < cells; x++)
                    {
                        if (materials[z * cells + x] == AgesPhysH.AGES_PHYS_HEIGHTFIELD_HOLE) continue;
                        int az = Mathf.Clamp((int)((z + 0.5f) / cells * h), 0, h - 1);
                        int ax = Mathf.Clamp((int)((cells - 1 - x + 0.5f) / cells * w), 0, w - 1);
                        int best = 0;
                        for (int l = 1; l < Mathf.Min(layers, 254); l++)
                            if (alpha[az, ax, l] > alpha[az, ax, best]) best = l;
                        materials[z * cells + x] = (byte)best;
                        anyMaterial |= best != 0;
                    }
            }
            return CookHeightField(res, res, heights, size.z / cells, size.x / cells, anyMaterial ? materials : null);
        }

        public static byte[] CookHeightField(int rows, int cols, float[] heights, float rowSpacing, float colSpacing, byte[] cellMaterials = null)
        {
            PhysSystem.Open();
            if (heights == null || heights.Length != rows * cols) throw new ArgumentException("heights must have rows * cols entries.");
            fixed (float* p = heights)
            fixed (byte* m = cellMaterials)
            {
                var desc = new AgesPhysHeightfieldCookDesc
                {
                    size = (uint)sizeof(AgesPhysHeightfieldCookDesc),
                    version = AgesPhysH.AGES_PHYS_HEIGHTFIELD_COOK_DESC_VERSION,
                    rows = (uint)rows,
                    cols = (uint)cols,
                    heights = new AgesCview { data = p, count = (ulong)heights.Length, stride = sizeof(float) },
                    row_spacing = rowSpacing,
                    col_spacing = colSpacing,
                };
                if (cellMaterials != null)
                    desc.cell_materials = new AgesCview { data = m, count = (ulong)cellMaterials.Length, stride = 1 };
                var d = &desc;
                return Collect("heightfield_cook", w => PhysSystem.Api.heightfield_cook(PhysSystem.Context, d, w));
            }
        }

        // ---- hashes -------------------------------------------------------------

        public static ulong HashBytes(byte[] bytes)
        {
            if (bytes == null) return 0;
            fixed (byte* p = bytes) return PhysSystem.Fnv64(p, bytes.Length);
        }

        public static ulong HashMesh(Mesh mesh, AgesGeometryKind kind, float margin, bool noSimplify)
        {
            ulong h = PhysSystem.Fnv64((ulong)(int)kind);
            var v = mesh.vertices;
            fixed (Vector3* p = v) h = PhysSystem.Fnv64((byte*)p, (long)v.Length * sizeof(Vector3), h);
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var t = mesh.GetIndices(s);
                fixed (int* p = t) h = PhysSystem.Fnv64((byte*)p, (long)t.Length * sizeof(int), h);
            }
            if (kind == AgesGeometryKind.Convex)
            {
                h = PhysSystem.Fnv64((ulong)*(uint*)&margin, h);
                h = PhysSystem.Fnv64(noSimplify ? 1UL : 0UL, h);
            }
            return h;
        }

        public static ulong HashTerrain(TerrainData terrain)
        {
            int res = terrain.heightmapResolution;
            ulong h = PhysSystem.Fnv64((ulong)res);
            var heights = terrain.GetHeights(0, 0, res, res);
            fixed (float* p = heights) h = PhysSystem.Fnv64((byte*)p, (long)res * res * sizeof(float), h);
            var size = terrain.size;
            h = PhysSystem.Fnv64((byte*)&size, sizeof(Vector3), h);
            int cells = res - 1;
            if (terrain.holesResolution == cells)
            {
                var holes = terrain.GetHoles(0, 0, cells, cells);
                fixed (bool* p = holes) h = PhysSystem.Fnv64((byte*)p, (long)cells * cells, h);
            }
            return h;
        }
    }
}
