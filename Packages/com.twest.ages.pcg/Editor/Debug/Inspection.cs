// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>One data item a kept node produced (ages_pcg_data_info).</summary>
    internal struct DataItem
    {
        public uint pinLabel;
        public uint kind;
        public long elements;
        public int tags;
        public Bounds bounds;
    }

    internal struct AttributeColumn
    {
        public uint nameId;
        public string name;
        public int type;
        public int domain;
    }

    /// <summary>
    /// Typed, allocating wrappers over the library's inspection calls, for editor tools.
    /// Everything here reads the generator that a <see cref="ProceduralGenerator"/> owns
    /// in its scene's world.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static unsafe class Inspection
    {
        public static bool TryResolve(ProceduralGenerator generator, out ProceduralWorld world, out AgesPcgGenerator handle)
        {
            world = null;
            handle = default;
            if (generator == null || !PcgSystem.Handle.IsAttached) return false;
            world = ProceduralWorld.For(generator.gameObject.scene);
            return world != null && world.IsCreated && world.TryGetNative(generator, out handle);
        }

        static ref AgesPcgApi Api => ref PcgSystem.Handle.Api;
        static void* Ctx => PcgSystem.Handle.Context;

        /// <summary>The blob index of a graph node, or -1.</summary>
        public static int NodeIndex(ProceduralGraphAsset graph, Hash128 nodeId)
        {
            if (graph != null)
                foreach (var n in graph.nodes)
                    if (n.id == nodeId) return n.nodeIndex;
            return -1;
        }

        public static bool Enable(AgesPcgGenerator generator, int node, bool on) =>
            Api.inspect_set(Ctx, generator, (uint)node, on ? 1u : 0u) >= 0;

        static readonly Dictionary<object, (ulong generator, int node)> s_Kept = new Dictionary<object, (ulong, int)>();

        /// <summary>
        /// Keeps one node's output readable for <paramref name="owner"/> (a window or tool),
        /// releasing what that owner kept before. Several owners may keep the same node.
        /// </summary>
        /// <returns>True when the owner now keeps something it did not before.</returns>
        public static bool Keep(object owner, AgesPcgGenerator generator, int node)
        {
            var next = (generator.id, node);
            s_Kept.TryGetValue(owner, out var previous);
            if (previous == next) return false;
            Release(owner);
            if (generator.id == 0 || node < 0 || !PcgSystem.Handle.IsAttached || !Enable(generator, node, true)) return false;
            s_Kept[owner] = next;
            return true;
        }

        public static void Release(object owner)
        {
            if (!s_Kept.TryGetValue(owner, out var kept)) return;
            s_Kept.Remove(owner);
            if (!s_Kept.ContainsValue(kept) && PcgSystem.Handle.IsAttached)
                Enable(new AgesPcgGenerator { id = kept.generator }, kept.node, false);
        }

        /// <summary>Cells that spawned something, from the world's batches.</summary>
        public static List<AgesPcgCellKey> Cells(ProceduralWorld world, AgesPcgGenerator generator)
        {
            var cells = new List<AgesPcgCellKey>();
            var seen = new HashSet<(int, int, int, uint)>();
            foreach (var id in world.BatchIds)
            {
                if (!world.TryGetBatchInfo(id, out var info) || info.generator.id != generator.id) continue;
                var c = info.cell;
                if (seen.Add((c.x, c.y, c.z, c.grid_m))) cells.Add(c);
            }
            cells.Sort((a, b) => a.grid_m != b.grid_m ? a.grid_m.CompareTo(b.grid_m)
                : a.x != b.x ? a.x.CompareTo(b.x) : a.y != b.y ? a.y.CompareTo(b.y) : a.z.CompareTo(b.z));
            return cells;
        }

        public static Bounds ToBounds(in AgesPcgDbox box)
        {
            var min = new Vector3((float)box.min.x, (float)box.min.y, (float)box.min.z);
            var max = new Vector3((float)box.max.x, (float)box.max.y, (float)box.max.z);
            var bounds = new Bounds();
            if (min.x <= max.x) bounds.SetMinMax(min, max);
            return bounds;
        }

        public static List<DataItem> Data(AgesPcgGenerator generator, AgesPcgCellKey? cell, int node)
        {
            var result = new List<DataItem>();
            AgesPcgCellKey key = cell ?? default;
            AgesPcgCellKey* k = cell.HasValue ? &key : null;
            uint count = 0;
            Api.inspect_data(Ctx, generator, k, (uint)node, null, 0, &count);
            if (count == 0) return result;
            var items = new AgesPcgDataInfo[count];
            fixed (AgesPcgDataInfo* p = items)
            {
                if (Api.inspect_data(Ctx, generator, k, (uint)node, p, count, &count) < 0) return result;
                for (int i = 0; i < count; i++)
                    result.Add(new DataItem
                    {
                        pinLabel = p[i].pin_label,
                        kind = p[i].kind,
                        elements = (long)p[i].element_count,
                        tags = (int)p[i].tag_count,
                        bounds = ToBounds(p[i].bounds),
                    });
            }
            return result;
        }

        /// <summary>Attribute names seen by the last inspections, for selector completion.</summary>
        public static readonly SortedSet<string> SeenAttributes = new SortedSet<string>(StringComparer.Ordinal);

        public static List<AttributeColumn> Attributes(AgesPcgWorld world, AgesPcgGenerator generator, AgesPcgCellKey? cell,
                                                       int node, int data)
        {
            var result = new List<AttributeColumn>();
            AgesPcgCellKey key = cell ?? default;
            AgesPcgCellKey* k = cell.HasValue ? &key : null;
            uint count = 0;
            Api.inspect_attributes(Ctx, generator, k, (uint)node, (uint)data, null, 0, &count);
            if (count == 0) return result;
            var items = new AgesPcgAttrInfo[count];
            fixed (AgesPcgAttrInfo* p = items)
            {
                if (Api.inspect_attributes(Ctx, generator, k, (uint)node, (uint)data, p, count, &count) < 0) return result;
                for (int i = 0; i < count; i++)
                {
                    string name = PcgSystem.Text(world, p[i].name_id);
                    if (!string.IsNullOrEmpty(name)) SeenAttributes.Add(name);
                    result.Add(new AttributeColumn
                    {
                        nameId = p[i].name_id,
                        name = string.IsNullOrEmpty(name) ? $"#{p[i].name_id:x8}" : name,
                        type = p[i].type,
                        domain = p[i].domain,
                    });
                }
            }
            return result;
        }

        public static AgesPcgPoint[] Points(AgesPcgGenerator generator, AgesPcgCellKey? cell, int node, int data, long max)
        {
            if (max <= 0) return Array.Empty<AgesPcgPoint>();
            var points = new AgesPcgPoint[max];
            AgesPcgCellKey key = cell ?? default;
            AgesPcgCellKey* k = cell.HasValue ? &key : null;
            ulong count = 0;
            fixed (AgesPcgPoint* p = points)
            {
                var view = new AgesView { data = p, count = (ulong)max, stride = (uint)sizeof(AgesPcgPoint) };
                if (Api.inspect_points(Ctx, generator, k, (uint)node, (uint)data, 0, view, &count) < 0)
                    return Array.Empty<AgesPcgPoint>();
            }
            if ((long)count < max) Array.Resize(ref points, (int)count);
            return points;
        }

        public static int Size(int type)
        {
            switch (type)
            {
                case AgesPcgH.AGES_PCG_ATTR_F32:
                case AgesPcgH.AGES_PCG_ATTR_I32:
                case AgesPcgH.AGES_PCG_ATTR_BOOL:
                case AgesPcgH.AGES_PCG_ATTR_NAME:
                case AgesPcgH.AGES_PCG_ATTR_STRING: return 4;
                case AgesPcgH.AGES_PCG_ATTR_F64:
                case AgesPcgH.AGES_PCG_ATTR_I64:
                case AgesPcgH.AGES_PCG_ATTR_ASSET: return 8;
                case AgesPcgH.AGES_PCG_ATTR_VEC2: return 16;
                case AgesPcgH.AGES_PCG_ATTR_VEC3:
                case AgesPcgH.AGES_PCG_ATTR_EULER: return 24;
                case AgesPcgH.AGES_PCG_ATTR_VEC4:
                case AgesPcgH.AGES_PCG_ATTR_QUAT: return 32;
                case AgesPcgH.AGES_PCG_ATTR_TRANSFORM: return 80;
                default: return 0;
            }
        }

        /// <summary>The raw bytes of one column, <see cref="Size"/> bytes per row.</summary>
        public static byte[] Values(AgesPcgGenerator generator, AgesPcgCellKey? cell, int node, int data, AttributeColumn column,
                                    long max, out long rows)
        {
            rows = 0;
            int size = Size(column.type);
            if (size == 0 || max <= 0) return Array.Empty<byte>();
            var bytes = new byte[max * size];
            AgesPcgCellKey key = cell ?? default;
            AgesPcgCellKey* k = cell.HasValue ? &key : null;
            ulong count = 0;
            fixed (byte* p = bytes)
            {
                var view = new AgesView { data = p, count = (ulong)max, stride = (uint)size };
                if (Api.inspect_values(Ctx, generator, k, (uint)node, (uint)data, column.nameId, 0, view, &count) < 0)
                    return Array.Empty<byte>();
            }
            rows = (long)count;
            return bytes;
        }

        /// <summary>One value of a column as text.</summary>
        public static string Format(AgesPcgWorld world, AttributeColumn column, byte[] bytes, long row)
        {
            int size = Size(column.type);
            if (size == 0 || (row + 1) * size > bytes.Length) return "";
            fixed (byte* all = bytes)
            {
                byte* p = all + row * size;
                var d = (double*)p;
                switch (column.type)
                {
                    case AgesPcgH.AGES_PCG_ATTR_F32: return Number(*(float*)p);
                    case AgesPcgH.AGES_PCG_ATTR_F64: return Number(*d);
                    case AgesPcgH.AGES_PCG_ATTR_I32: return (*(int*)p).ToString();
                    case AgesPcgH.AGES_PCG_ATTR_I64: return (*(long*)p).ToString();
                    case AgesPcgH.AGES_PCG_ATTR_BOOL: return *(uint*)p != 0 ? "true" : "false";
                    case AgesPcgH.AGES_PCG_ATTR_NAME: return PcgSystem.Text(world, *(uint*)p);
                    case AgesPcgH.AGES_PCG_ATTR_STRING: return PcgSystem.Text(world, *(uint*)p, true);
                    case AgesPcgH.AGES_PCG_ATTR_ASSET: return (*(ulong*)p).ToString("x");
                    case AgesPcgH.AGES_PCG_ATTR_VEC2: return Vector(d, 2);
                    case AgesPcgH.AGES_PCG_ATTR_VEC3:
                    case AgesPcgH.AGES_PCG_ATTR_EULER: return Vector(d, 3);
                    case AgesPcgH.AGES_PCG_ATTR_VEC4:
                    case AgesPcgH.AGES_PCG_ATTR_QUAT: return Vector(d, 4);
                    case AgesPcgH.AGES_PCG_ATTR_TRANSFORM: return $"pos {Vector(d + 4, 3)} scale {Vector(d + 7, 3)}";
                    default: return "";
                }
            }
        }

        public static string Number(double v) => v.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);

        static string Vector(double* d, int n)
        {
            var parts = new string[n];
            for (int i = 0; i < n; i++) parts[i] = Number(d[i]);
            return string.Join(", ", parts);
        }

        public static AgesPcgNodeStat[] Stats(AgesPcgGenerator generator)
        {
            uint count = 0;
            Api.node_stats(Ctx, generator, null, 0, &count);
            if (count == 0) return Array.Empty<AgesPcgNodeStat>();
            var stats = new AgesPcgNodeStat[count];
            fixed (AgesPcgNodeStat* p = stats)
                if (Api.node_stats(Ctx, generator, p, count, &count) < 0) return Array.Empty<AgesPcgNodeStat>();
            return stats;
        }

        /// <summary>Makes the library know the text of the names a graph uses.</summary>
        public static void RegisterNames(ProceduralGraphAsset graph)
        {
            var report = GraphImportReport.For(graph);
            if (report == null) return;
            foreach (var name in report.names) PcgSystem.RegisterName(name);
        }
    }
}
