// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.GraphToolkit.Editor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    // Marker types of the graph's ports. One per kind of data a wire can carry; the
    // masks mirror the library's AGES_PCG_DATA_* bits, so the graph window allows
    // exactly the wires the native compiler accepts.

    /// <summary>Points: the output of samplers and point operations.</summary>
    [Serializable] public sealed class PointData { }
    /// <summary>Splines (curves).</summary>
    [Serializable] public sealed class SplineData { }
    /// <summary>Surfaces: terrain heightfields and host surfaces answered by ray queries.</summary>
    [Serializable] public sealed class SurfaceData { }
    /// <summary>Oriented boxes, such as the generator's own bounds.</summary>
    [Serializable] public sealed class VolumeData { }
    /// <summary>Triangle meshes.</summary>
    [Serializable] public sealed class MeshData { }
    /// <summary>Anything with a position and bounds.</summary>
    [Serializable] public sealed class SpatialData { }
    /// <summary>Attribute sets without positions: parameters and overrides.</summary>
    [Serializable] public sealed class ParamData { }
    /// <summary>Any data.</summary>
    [Serializable] public sealed class AnyData { }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class PortTypes
    {
        /// <summary>The name of one AGES_PCG_DATA_* bit.</summary>
        public static string KindName(int kind) => kind switch
        {
            (int)AgesPcgH.AGES_PCG_DATA_POINT => "points",
            (int)AgesPcgH.AGES_PCG_DATA_SPLINE => "spline",
            (int)AgesPcgH.AGES_PCG_DATA_HEIGHTFIELD => "heightfield",
            (int)AgesPcgH.AGES_PCG_DATA_VOLUME => "volume",
            (int)AgesPcgH.AGES_PCG_DATA_MESH => "mesh",
            (int)AgesPcgH.AGES_PCG_DATA_COMPOSITE => "composite",
            (int)AgesPcgH.AGES_PCG_DATA_PARAM => "attributes",
            _ => "data",
        };

        const uint Point = AgesPcgH.AGES_PCG_DATA_POINT;
        const uint Curve = AgesPcgH.AGES_PCG_DATA_CURVE;
        const uint Surface = AgesPcgH.AGES_PCG_DATA_SURFACE;
        const uint Volume = AgesPcgH.AGES_PCG_DATA_VOLUME;
        const uint Mesh = AgesPcgH.AGES_PCG_DATA_MESH;
        const uint Composite = AgesPcgH.AGES_PCG_DATA_COMPOSITE;
        const uint Param = AgesPcgH.AGES_PCG_DATA_PARAM;

        /// <summary>The marker type for a port that accepts or produces <paramref name="mask"/>.</summary>
        public static Type For(uint mask)
        {
            if (mask == Point) return typeof(PointData);
            if (mask == Param) return typeof(ParamData);
            if (mask == Volume) return typeof(VolumeData);
            if (mask == Mesh) return typeof(MeshData);
            if (mask != 0 && (mask & ~Curve) == 0) return typeof(SplineData);
            if ((mask & Surface) != 0 && (mask & ~(Surface | Composite)) == 0) return typeof(SurfaceData);
            if ((mask & ~AgesPcgH.AGES_PCG_DATA_SPATIAL) == 0 && mask != 0) return typeof(SpatialData);
            return typeof(AnyData);
        }

        /// <summary>The data a port of this type carries; 0 for types the graph does not wire.</summary>
        public static uint MaskOf(Type type)
        {
            if (type == typeof(PointData)) return Point;
            if (type == typeof(SplineData)) return Curve;
            if (type == typeof(SurfaceData)) return Surface | Composite;
            if (type == typeof(VolumeData)) return Volume;
            if (type == typeof(MeshData)) return Mesh;
            if (type == typeof(SpatialData)) return AgesPcgH.AGES_PCG_DATA_SPATIAL;
            if (type == typeof(ParamData)) return Param;
            if (type == typeof(AnyData)) return AgesPcgH.AGES_PCG_DATA_ANY;
            // Blackboard values and constants reach the library as parameter data.
            if (IsValueType(type)) return Param;
            return 0;
        }

        public static bool IsValueType(Type type) =>
            type == typeof(float) || type == typeof(int) || type == typeof(bool) || type == typeof(Vector3) ||
            type == typeof(string);

        /// <summary>A data input takes any number of wires unless <paramref name="single"/>.</summary>
        public static void AddInput(Node.IPortDefinitionContext context, string name, uint mask, string display = null,
                                    bool single = false)
        {
            var port = context.AddInputPort(name).WithDataType(For(mask))
                              .WithCapacity(single ? PortCapacity.Single : PortCapacity.Multi);
            if (display != null) port.WithDisplayName(display);
            port.Build();
        }

        public static void AddOutput(Node.IPortDefinitionContext context, string name, uint mask) =>
            context.AddOutputPort(name).WithDataType(For(mask)).Build();

        static readonly (Type type, Color color)[] s_Colors =
        {
            (typeof(PointData), new Color(0.36f, 0.68f, 0.98f)),
            (typeof(SplineData), new Color(0.98f, 0.62f, 0.25f)),
            (typeof(SurfaceData), new Color(0.45f, 0.80f, 0.40f)),
            (typeof(VolumeData), new Color(0.95f, 0.45f, 0.55f)),
            (typeof(MeshData), new Color(0.70f, 0.55f, 0.95f)),
            (typeof(SpatialData), new Color(0.80f, 0.80f, 0.35f)),
            (typeof(ParamData), new Color(0.35f, 0.85f, 0.80f)),
            (typeof(AnyData), new Color(0.75f, 0.75f, 0.75f)),
        };

        public static (Type type, Color color)[] Colors => s_Colors;
    }
}
