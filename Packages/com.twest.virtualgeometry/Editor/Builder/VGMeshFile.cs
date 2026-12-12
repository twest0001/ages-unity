// The .vgeo binary format (little-endian, versioned) and the fallback mesh derived from it.
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace VirtualGeometry.EditorTools
{
    internal static class VGMeshFile
    {
        const uint Magic = 0x4F454756; // "VGEO"
        public const int Version = 1;

        public static void Write(string path, VGMeshAsset a)
        {
            using var stream = new FileStream(path, FileMode.Create, FileAccess.Write);
            using var w = new BinaryWriter(stream);
            w.Write(Magic);
            w.Write(Version);
            w.Write(VGConstants.ContractVersion);
            w.Write(a.formatVersion);
            Write(w, a.bounds.center);
            Write(w, a.bounds.extents);
            w.Write(a.lodLevelCount);
            w.Write(a.materialSlotCount);
            w.Write(a.SourceTriangleCount);
            string guid = "";
            long localId = 0;
            if (a.sourceMesh != null && !AssetDatabase.TryGetGUIDAndLocalFileIdentifier(a.sourceMesh, out guid, out localId))
                guid = "";
            w.Write(guid ?? "");
            w.Write(localId);
            w.Write(a.clusters.Length);
            w.Write(a.vertices.Length);
            w.Write(a.triangles.Length);
            w.Flush();
            stream.Write(MemoryMarshal.AsBytes(a.clusters.AsSpan()));
            stream.Write(MemoryMarshal.AsBytes(a.vertices.AsSpan()));
            stream.Write(MemoryMarshal.AsBytes(a.triangles.AsSpan()));
        }

        public static VGMeshAsset Read(string path, out string sourceGuid, out long sourceLocalId)
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read);
            using var r = new BinaryReader(stream);
            if (r.ReadUInt32() != Magic) throw new InvalidDataException($"{path}: not a .vgeo file");
            int version = r.ReadInt32(), contract = r.ReadInt32();
            if (version != Version || contract != VGConstants.ContractVersion)
                throw new InvalidDataException($"{path}: version {version}/{contract} is outdated, rebuild it");
            var a = ScriptableObject.CreateInstance<VGMeshAsset>();
            a.formatVersion = r.ReadInt32();
            Vector3 center = ReadVector(r), extents = ReadVector(r);
            a.bounds = new Bounds(center, extents * 2f);
            a.lodLevelCount = r.ReadInt32();
            a.materialSlotCount = r.ReadInt32();
            a.SourceTriangleCount = r.ReadInt32();
            sourceGuid = r.ReadString();
            sourceLocalId = r.ReadInt64();
            int clusters = r.ReadInt32(), vertices = r.ReadInt32(), triangles = r.ReadInt32();
            a.clusters = new VGCluster[clusters];
            a.vertices = new VGVertex[vertices];
            a.triangles = new uint[triangles];
            Fill(stream, MemoryMarshal.AsBytes(a.clusters.AsSpan()));
            Fill(stream, MemoryMarshal.AsBytes(a.vertices.AsSpan()));
            Fill(stream, MemoryMarshal.AsBytes(a.triangles.AsSpan()));
            return a;
        }

        static void Write(BinaryWriter w, Vector3 v) { w.Write(v.x); w.Write(v.y); w.Write(v.z); }
        static Vector3 ReadVector(BinaryReader r) => new Vector3(r.ReadSingle(), r.ReadSingle(), r.ReadSingle());

        static void Fill(Stream s, Span<byte> bytes)
        {
            while (bytes.Length > 0)
            {
                int n = s.Read(bytes);
                if (n <= 0) throw new EndOfStreamException("truncated .vgeo file");
                bytes = bytes.Slice(n);
            }
        }

        /// <summary>Finest DAG cut (one object-space error threshold) with at most 5% of the source triangles (min 256).</summary>
        public static Mesh CreateFallbackMesh(VGMeshAsset a)
        {
            var delta = new SortedDictionary<float, long>();
            foreach (var c in a.clusters)
            {
                delta.TryGetValue(c.lodError, out long d);
                delta[c.lodError] = d + c.TriangleCount;
                delta.TryGetValue(c.parentLodError, out d);
                delta[c.parentLodError] = d - c.TriangleCount;
            }
            long budget = Math.Max(a.SourceTriangleCount / 20, 256), running = 0;
            float threshold = 0f;
            foreach (var pair in delta)
            {
                if (pair.Key >= VGConstants.InfiniteError) break;
                running += pair.Value;
                threshold = pair.Key;
                if (running <= budget) break;
            }

            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var tangents = new List<Vector4>();
            bool anyTangent = false;
            var map = new Dictionary<(float, float, float, uint, float, float, uint, uint), int>();
            var submeshes = new List<int>[Math.Max(1, a.materialSlotCount)];
            for (int s = 0; s < submeshes.Length; s++) submeshes[s] = new List<int>();
            foreach (var c in a.clusters)
            {
                if (!(c.lodError <= threshold && c.parentLodError > threshold)) continue;
                var list = submeshes[c.MaterialSlot];
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(a.triangles[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    for (int k = 0; k < 3; k++)
                    {
                        var v = a.vertices[c.vertexOffset + (k == 0 ? i0 : k == 1 ? i1 : i2)];
                        var key = (v.position.x, v.position.y, v.position.z, v.normalOct, v.uv.x, v.uv.y, v.tangentOct, v.tangentFlags);
                        if (!map.TryGetValue(key, out int index))
                        {
                            index = positions.Count;
                            map.Add(key, index);
                            positions.Add(v.position);
                            normals.Add(VGPacking.DecodeOctNormal(v.normalOct));
                            uvs.Add(v.uv);
                            tangents.Add(v.Tangent);
                            anyTangent |= v.HasTangent;
                        }
                        list.Add(index);
                    }
                }
            }

            var mesh = new Mesh { name = a.name + "_Fallback" };
            if (positions.Count > 65535) mesh.indexFormat = IndexFormat.UInt32;
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            if (anyTangent) mesh.SetTangents(tangents);
            mesh.subMeshCount = submeshes.Length;
            for (int s = 0; s < submeshes.Length; s++) mesh.SetTriangles(submeshes[s], s, false);
            mesh.bounds = a.bounds;
            return mesh;
        }
    }
}
