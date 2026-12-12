// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Geometry
{
    /// <summary>How a UnityEngine.Mesh is read.</summary>
    [Serializable]
    public struct ImportOptions
    {
        [Tooltip("Keep every input vertex separate instead of joining vertices at the same position.")]
        public bool noWeld;
        [Tooltip("Join positions closer than this (m). 0 = only bit-identical positions.")]
        public float weldTolerance;
        [Tooltip("Fail on a triangle that uses a vertex twice instead of dropping it.")]
        public bool failOnDegenerate;
    }

    /// <summary>What goes into the exported UnityEngine.Mesh. Zero = everything the mesh has.</summary>
    [Serializable]
    public struct ExportOptions
    {
        [Tooltip("Leave normals out of the exported mesh.")]
        public bool noNormals;
        [Tooltip("Leave tangents out of the exported mesh.")]
        public bool noTangents;
        [Tooltip("Leave vertex colors out of the exported mesh.")]
        public bool noColors;
        [Tooltip("Leave texture coordinates out of the exported mesh.")]
        public bool noUvs;
        [Tooltip("One submesh, whatever the material ids say.")]
        public bool singleSubmesh;
    }

    public sealed unsafe partial class AgesMesh
    {
        /// <summary>Material ids above this are compacted instead of getting a submesh each.</summary>
        const int MaxSparseSubmeshes = 64;

        public static AgesMesh FromMesh(Mesh mesh, ImportOptions options = default, MeshOwner owner = MeshOwner.Transient)
        {
            var result = new AgesMesh(owner);
            try
            {
                result.SetMesh(mesh, options).ThrowIfFailed();
                return result;
            }
            catch
            {
                result.Dispose();
                throw;
            }
        }

        /// <summary>Replaces the contents with the triangles of a Unity mesh.</summary>
        public GeometryReport SetMesh(Mesh mesh, ImportOptions options = default)
        {
            if (mesh == null) throw new ArgumentNullException(nameof(mesh));
            Complete();
            using (var array = Mesh.AcquireReadOnlyMeshData(mesh))
            {
                var report = Import(array[0], mesh, options);
                report.Operation = "Import " + mesh.name;
                return report;
            }
        }

        GeometryReport Import(Mesh.MeshData data, Mesh source, ImportOptions options)
        {
            var h = GeomSystem.Open();
            var temps = new TempArrays();
            try
            {
                int vertexCount = data.vertexCount;
                var desc = new AgesGeomMeshDesc
                {
                    size = (uint)sizeof(AgesGeomMeshDesc),
                    version = AgesGeomH.AGES_GEOM_MESH_DESC_VERSION,
                    index_format = AgesGeomH.AGES_GEOM_INDEX_U32,
                    flags = (options.noWeld ? AgesGeomH.AGES_GEOM_IMPORT_NO_WELD : 0u) |
                            (options.weldTolerance > 0 ? AgesGeomH.AGES_GEOM_IMPORT_WELD_TOLERANCE : 0u) |
                            (options.failOnDegenerate ? 0u : AgesGeomH.AGES_GEOM_IMPORT_SKIP_DEGENERATE),
                    weld_tolerance = Mathf.Max(0, options.weldTolerance),
                };
                bool lost = false;
                string note = null;

                if (vertexCount > 0)
                {
                    if (!Direct(data, VertexAttribute.Position, 3, vertexCount, out desc.positions))
                    {
                        var a = temps.Add<Vector3>(vertexCount);
                        data.GetVertices(a);
                        desc.positions = AgesCore.ReadView(a);
                    }
                    if (data.HasVertexAttribute(VertexAttribute.Normal) &&
                        !Direct(data, VertexAttribute.Normal, 3, vertexCount, out desc.normals))
                    {
                        var a = temps.Add<Vector3>(vertexCount);
                        data.GetNormals(a);
                        desc.normals = AgesCore.ReadView(a);
                    }
                    if (data.HasVertexAttribute(VertexAttribute.Tangent) && data.HasVertexAttribute(VertexAttribute.Normal) &&
                        !Direct(data, VertexAttribute.Tangent, 4, vertexCount, out desc.tangents))
                    {
                        var a = temps.Add<Vector4>(vertexCount);
                        data.GetTangents(a);
                        desc.tangents = AgesCore.ReadView(a);
                    }
                    if (data.HasVertexAttribute(VertexAttribute.Color) &&
                        !Direct(data, VertexAttribute.Color, 4, vertexCount, out desc.colors))
                    {
                        var a = temps.Add<Color>(vertexCount);
                        data.GetColors(a);
                        desc.colors = AgesCore.ReadView(a);
                    }
                }

                int mask = 0, layers = 0;
                for (int channel = 0; channel < 8; channel++)
                {
                    if (!data.HasVertexAttribute(VertexAttribute.TexCoord0 + channel)) continue;
                    mask |= 1 << channel;
                    layers = channel + 1;
                    lost |= data.GetVertexAttributeDimension(VertexAttribute.TexCoord0 + channel) > 2;
                }
                if (lost) note = "UV components past the second are not kept";
                NativeArray<Vector2> zeros = default;
                for (int channel = 0; channel < layers && vertexCount > 0; channel++)
                {
                    AgesCview view;
                    if ((mask & (1 << channel)) == 0)
                    {
                        // A gap (e.g. UV0 and UV2 only): a layer of zeros keeps the channel numbers.
                        if (!zeros.IsCreated) zeros = temps.Add<Vector2>(vertexCount, NativeArrayOptions.ClearMemory);
                        view = AgesCore.ReadView(zeros);
                    }
                    else if (!Direct(data, VertexAttribute.TexCoord0 + channel, 2, vertexCount, out view))
                    {
                        var a = temps.Add<Vector2>(vertexCount);
                        data.GetUVs(channel, a);
                        view = AgesCore.ReadView(a);
                    }
                    SetUv(ref desc, channel, view);
                }
                desc.uv_layer_count = (uint)layers;

                int subMeshes = data.subMeshCount;
                long indexCount = 0;
                int skippedSubmeshes = 0;
                for (int s = 0; s < subMeshes; s++)
                {
                    var sm = data.GetSubMesh(s);
                    if (sm.topology == MeshTopology.Triangles) indexCount += sm.indexCount / 3 * 3;
                    else skippedSubmeshes++;
                }
                if (skippedSubmeshes > 0) note = Join(note, "line and point submeshes are not kept");

                bool u16 = data.indexFormat == IndexFormat.UInt16;
                var first = subMeshes == 1 ? data.GetSubMesh(0) : default;
                if (subMeshes == 1 && first.topology == MeshTopology.Triangles && first.baseVertex == 0 && first.indexStart == 0 &&
                    first.indexCount % 3 == 0 && first.indexCount > 0)
                {
                    desc.index_format = u16 ? AgesGeomH.AGES_GEOM_INDEX_U16 : AgesGeomH.AGES_GEOM_INDEX_U32;
                    var raw = data.GetIndexData<byte>();
                    desc.indices = new AgesCview
                    {
                        data = raw.GetUnsafeReadOnlyPtr(),
                        count = (ulong)first.indexCount,
                        stride = u16 ? 2u : 4u,
                    };
                }
                else if (indexCount > 0)
                {
                    var indices = temps.Add<uint>(checked((int)indexCount));
                    var materials = temps.Add<int>((int)(indexCount / 3));
                    var raw16 = u16 ? data.GetIndexData<ushort>() : default;
                    var raw32 = u16 ? default : data.GetIndexData<uint>();
                    int at = 0;
                    for (int s = 0; s < subMeshes; s++)
                    {
                        var sm = data.GetSubMesh(s);
                        if (sm.topology != MeshTopology.Triangles) continue;
                        int n = sm.indexCount / 3 * 3;
                        for (int i = 0; i < n; i++)
                            indices[at + i] = (uint)((u16 ? raw16[sm.indexStart + i] : (int)raw32[sm.indexStart + i]) + sm.baseVertex);
                        for (int t = 0; t < n / 3; t++) materials[at / 3 + t] = s;
                        at += n;
                    }
                    desc.indices = AgesCore.ReadView(indices);
                    if (subMeshes > 1) desc.material_ids = AgesCore.ReadView(materials);
                }

                if (source != null && (source.blendShapeCount > 0 || data.HasVertexAttribute(VertexAttribute.BlendWeight)))
                    note = Join(note, "skin weights and blend shapes are not kept");

                var raw_report = new AgesGeomReport { size = (uint)sizeof(AgesGeomReport), version = AgesGeomH.AGES_GEOM_REPORT_VERSION };
                var exec = new AgesGeomExec
                {
                    size = (uint)sizeof(AgesGeomExec),
                    version = AgesGeomH.AGES_GEOM_EXEC_VERSION,
                    report = &raw_report,
                };
                int result = h.Api.mesh_set_arrays(h.Context, handle, &desc, &exec);
                AgesHost.DrainLog();
                if (result >= 0)
                {
                    uvMask = mask;
                    submeshCount = subMeshes;
                }
                return new GeometryReport
                {
                    Result = result,
                    Warnings = (GeometryWarnings)raw_report.warnings,
                    Note = note,
                };
            }
            finally { temps.Dispose(); }
        }

        static string Join(string a, string b) => string.IsNullOrEmpty(a) ? b : a + "; " + b;

        static void SetUv(ref AgesGeomMeshDesc d, int channel, AgesCview v)
        {
            switch (channel)
            {
                case 0: d.uvs_0 = v; break;
                case 1: d.uvs_1 = v; break;
                case 2: d.uvs_2 = v; break;
                case 3: d.uvs_3 = v; break;
                case 4: d.uvs_4 = v; break;
                case 5: d.uvs_5 = v; break;
                case 6: d.uvs_6 = v; break;
                default: d.uvs_7 = v; break;
            }
        }

        static void SetUv(ref AgesGeomMeshOut o, int channel, AgesView v)
        {
            switch (channel)
            {
                case 0: o.uvs_0 = v; break;
                case 1: o.uvs_1 = v; break;
                case 2: o.uvs_2 = v; break;
                case 3: o.uvs_3 = v; break;
                case 4: o.uvs_4 = v; break;
                case 5: o.uvs_5 = v; break;
                case 6: o.uvs_6 = v; break;
                default: o.uvs_7 = v; break;
            }
        }

        /// <summary>A zero-copy view of a float32 vertex stream, if the mesh stores one.</summary>
        static bool Direct(Mesh.MeshData data, VertexAttribute attribute, int dimension, int vertexCount, out AgesCview view)
        {
            view = default;
            if (data.GetVertexAttributeFormat(attribute) != VertexAttributeFormat.Float32 ||
                data.GetVertexAttributeDimension(attribute) < dimension)
                return false;
            int stream = data.GetVertexAttributeStream(attribute);
            var bytes = data.GetVertexData<byte>(stream);
            view = new AgesCview
            {
                data = (byte*)bytes.GetUnsafeReadOnlyPtr() + data.GetVertexAttributeOffset(attribute),
                count = (ulong)vertexCount,
                stride = (uint)data.GetVertexBufferStride(stream),
            };
            return true;
        }

        // ---- export --------------------------------------------------------------

        public Mesh ToMesh(ExportOptions options = default)
        {
            var mesh = new Mesh { name = "AGES Mesh" };
            ToMesh(mesh, options);
            return mesh;
        }

        public void ToMesh(Mesh target, ExportOptions options = default) => Export(target, options, default, default);

        /// <summary>
        /// Export that also reports which mesh vertex each exported vertex came from and
        /// which mesh triangle each exported triangle came from (for highlights).
        /// </summary>
        public Mesh ToMeshWithSourceIds(out NativeArray<int> sourceVertex, out NativeArray<int> sourceTriangle, Allocator allocator)
        {
            var info = Info;
            var mesh = new Mesh { name = "AGES Mesh" };
            var desc = ExportDesc(info, default, true);
            var counts = Counts(desc);
            sourceVertex = new NativeArray<int>((int)counts.vertex_count, allocator);
            sourceTriangle = new NativeArray<int>((int)(counts.index_count / 3), allocator);
            Export(mesh, default, sourceVertex, sourceTriangle);
            return mesh;
        }

        AgesGeomExportDesc ExportDesc(in AgesGeomMeshInfo info, ExportOptions options, bool sourceIds)
        {
            uint flags = 0;
            if (!options.noNormals && (info.attributes & AgesGeomH.AGES_GEOM_ATTR_NORMALS) != 0)
                flags |= AgesGeomH.AGES_GEOM_EXPORT_NORMALS;
            if (!options.noNormals && !options.noTangents && (info.attributes & AgesGeomH.AGES_GEOM_ATTR_TANGENTS) != 0)
                flags |= AgesGeomH.AGES_GEOM_EXPORT_TANGENTS;
            if (!options.noColors && (info.attributes & AgesGeomH.AGES_GEOM_ATTR_COLORS) != 0)
                flags |= AgesGeomH.AGES_GEOM_EXPORT_COLORS;
            if (!options.singleSubmesh) flags |= AgesGeomH.AGES_GEOM_EXPORT_BY_MATERIAL;
            if (sourceIds) flags |= AgesGeomH.AGES_GEOM_EXPORT_SOURCE_IDS;
            return new AgesGeomExportDesc
            {
                size = (uint)sizeof(AgesGeomExportDesc),
                version = AgesGeomH.AGES_GEOM_EXPORT_DESC_VERSION,
                flags = flags,
                uv_layer_count = options.noUvs ? 0u : Math.Min(info.uv_layer_count, 8u),
            };
        }

        AgesGeomExportCounts Counts(AgesGeomExportDesc desc)
        {
            var h = GeomSystem.Open();
            var counts = new AgesGeomExportCounts
            {
                size = (uint)sizeof(AgesGeomExportCounts),
                version = AgesGeomH.AGES_GEOM_EXPORT_COUNTS_VERSION,
            };
            Check(h.Api.mesh_export_counts(h.Context, handle, &desc, &counts), "mesh_export_counts");
            return counts;
        }

        void Export(Mesh target, ExportOptions options, NativeArray<int> sourceVertex, NativeArray<int> sourceTriangle)
        {
            if (target == null) throw new ArgumentNullException(nameof(target));
            var info = Info;
            bool ids = sourceVertex.IsCreated;
            var desc = ExportDesc(info, options, ids);
            var counts = Counts(desc);
            int vertexCount = checked((int)counts.vertex_count);
            int indexCount = checked((int)counts.index_count);
            target.Clear();
            if (vertexCount == 0 || indexCount == 0) return;

            int layers = (int)desc.uv_layer_count;
            // Layers that only fill a gap between channels are exported to a scratch buffer.
            int mask = uvMask != 0 ? uvMask : (1 << layers) - 1;
            bool normals = (desc.flags & AgesGeomH.AGES_GEOM_EXPORT_NORMALS) != 0;
            bool tangents = (desc.flags & AgesGeomH.AGES_GEOM_EXPORT_TANGENTS) != 0;
            bool colors = (desc.flags & AgesGeomH.AGES_GEOM_EXPORT_COLORS) != 0;

            var temps = new TempArrays();
            var meshData = Mesh.AllocateWritableMeshData(1);
            bool applied = false;
            try
            {
                var data = meshData[0];
                var layout = temps.Add<VertexAttributeDescriptor>(12);
                int n = 0;
                layout[n++] = new VertexAttributeDescriptor(VertexAttribute.Position);
                if (normals) layout[n++] = new VertexAttributeDescriptor(VertexAttribute.Normal);
                if (tangents) layout[n++] = new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4);
                if (colors) layout[n++] = new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4);
                for (int i = 0; i < layers; i++)
                    if ((mask & (1 << i)) != 0)
                        layout[n++] = new VertexAttributeDescriptor(VertexAttribute.TexCoord0 + i, VertexAttributeFormat.Float32, 2);
                data.SetVertexBufferParams(vertexCount, layout.GetSubArray(0, n));

                var vertices = (byte*)data.GetVertexData<byte>().GetUnsafePtr();
                uint stride = (uint)data.GetVertexBufferStride(0);
                AgesView Stream(VertexAttribute a) => new AgesView
                {
                    data = vertices + data.GetVertexAttributeOffset(a),
                    count = (ulong)vertexCount,
                    stride = stride,
                };

                var o = new AgesGeomMeshOut { size = (uint)sizeof(AgesGeomMeshOut), version = AgesGeomH.AGES_GEOM_MESH_OUT_VERSION };
                o.positions = Stream(VertexAttribute.Position);
                if (normals) o.normals = Stream(VertexAttribute.Normal);
                if (tangents) o.tangents = Stream(VertexAttribute.Tangent);
                if (colors) o.colors = Stream(VertexAttribute.Color);
                NativeArray<Vector2> scratch = default;
                for (int i = 0; i < layers; i++)
                {
                    if ((mask & (1 << i)) != 0) SetUv(ref o, i, Stream(VertexAttribute.TexCoord0 + i));
                    else
                    {
                        if (!scratch.IsCreated) scratch = temps.Add<Vector2>(vertexCount);
                        SetUv(ref o, i, AgesCore.View(scratch));
                    }
                }

                bool u16 = vertexCount <= ushort.MaxValue;
                data.SetIndexBufferParams(indexCount, u16 ? IndexFormat.UInt16 : IndexFormat.UInt32);
                NativeArray<uint> wide = u16 ? temps.Add<uint>(indexCount) : data.GetIndexData<uint>();
                o.indices = AgesCore.View(wide);
                var submeshes = temps.Add<AgesGeomSubmesh>((int)Math.Max(1u, counts.submesh_count));
                o.submeshes = AgesCore.View(submeshes);
                if (ids)
                {
                    o.source_vertex = AgesCore.View(sourceVertex);
                    o.source_triangle = AgesCore.View(sourceTriangle);
                }

                var h = GeomSystem.Open();
                Check(h.Api.mesh_export(h.Context, handle, &desc, &o), "mesh_export");

                if (u16)
                {
                    var narrow = data.GetIndexData<ushort>();
                    for (int i = 0; i < indexCount; i++) narrow[i] = (ushort)wide[i];
                }

                SetSubmeshes(data, submeshes, (int)counts.submesh_count, indexCount, options.singleSubmesh);
                Mesh.ApplyAndDisposeWritableMeshData(meshData, target, MeshUpdateFlags.DontRecalculateBounds);
                applied = true;
                target.RecalculateBounds();
            }
            finally
            {
                if (!applied) meshData.Dispose();
                temps.Dispose();
            }
        }

        void SetSubmeshes(Mesh.MeshData data, NativeArray<AgesGeomSubmesh> exported, int exportedCount, int indexCount, bool single)
        {
            const MeshUpdateFlags Flags = MeshUpdateFlags.DontRecalculateBounds;
            if (single)
            {
                data.subMeshCount = 1;
                data.SetSubMesh(0, new SubMeshDescriptor(0, indexCount), Flags);
                return;
            }
            int highest = 0;
            for (int i = 0; i < exportedCount; i++) highest = Math.Max(highest, exported[i].material_id);
            // A material id keeps its submesh slot, so renderer materials still line up.
            bool bySlot = highest < MaxSparseSubmeshes;
            int count = bySlot ? Math.Max(Math.Max(1, submeshCount), highest + 1) : Math.Max(1, exportedCount);
            data.subMeshCount = count;
            for (int s = 0; s < count; s++) data.SetSubMesh(s, new SubMeshDescriptor(0, 0), Flags);
            for (int i = 0; i < exportedCount; i++)
            {
                var e = exported[i];
                int slot = bySlot ? Math.Max(0, e.material_id) : i;
                data.SetSubMesh(slot, new SubMeshDescriptor((int)e.first_index, (int)e.index_count), Flags);
            }
        }
    }

    /// <summary>Temporary native arrays freed together.</summary>
    internal struct TempArrays : IDisposable
    {
        System.Collections.Generic.List<IDisposable> _all;

        public NativeArray<T> Add<T>(int length, NativeArrayOptions options = NativeArrayOptions.UninitializedMemory)
            where T : struct
        {
            var a = new NativeArray<T>(length, Allocator.Persistent, options);
            (_all ?? (_all = new System.Collections.Generic.List<IDisposable>())).Add(a);
            return a;
        }

        public void Dispose()
        {
            if (_all == null) return;
            foreach (var a in _all) a.Dispose();
            _all = null;
        }
    }
}
