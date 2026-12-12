// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cloth.EditorTools
{
    /// <summary>
    /// Weight map editing on a sim LOD (what the painter window calls). Distance maps hold
    /// lengths in component units, every other map [0, 1].
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a constant table
    public static class ClothPaint
    {
        public static bool IsDistance(int target) =>
            target == AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE || target == AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_DISTANCE ||
            target == AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_RADIUS;

        public static readonly (int target, string name)[] Targets =
        {
            (AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, "Max Distance"),
            (AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_DISTANCE, "Backstop Distance"),
            (AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_RADIUS, "Backstop Radius"),
            (AgesClothConfigH.AGES_CLOTH_MAP_ANIM_DRIVE_STIFFNESS, "Anim Drive Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_ANIM_DRIVE_DAMPING, "Anim Drive Damping"),
            (AgesClothConfigH.AGES_CLOTH_MAP_TETHER_STIFFNESS, "Tether Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_TETHER_SCALE, "Tether Scale"),
            (AgesClothConfigH.AGES_CLOTH_MAP_DRAG, "Drag"),
            (AgesClothConfigH.AGES_CLOTH_MAP_LIFT, "Lift"),
            (AgesClothConfigH.AGES_CLOTH_MAP_OUTER_DRAG, "Outer Drag"),
            (AgesClothConfigH.AGES_CLOTH_MAP_OUTER_LIFT, "Outer Lift"),
            (AgesClothConfigH.AGES_CLOTH_MAP_EDGE_STIFFNESS, "Edge Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_BENDING_STIFFNESS, "Bending Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_AREA_STIFFNESS, "Area Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_BUCKLING_STIFFNESS, "Buckling Stiffness"),
            (AgesClothConfigH.AGES_CLOTH_MAP_PRESSURE, "Pressure"),
            (AgesClothConfigH.AGES_CLOTH_MAP_FLATNESS_RATIO, "Flatness Ratio"),
        };

        public static string TargetName(int target)
        {
            foreach (var t in Targets)
                if (t.target == target) return t.name;
            return "target " + target;
        }

        static float Clamp(int target, float v) => IsDistance(target) ? Mathf.Max(0, v) : Mathf.Clamp01(v);

        public static void Fill(ClothSimLod lod, int target, float value)
        {
            var values = lod.GetOrAddMap(target, 0).values;
            for (int i = 0; i < values.Length; i++) values[i] = Clamp(target, value);
        }

        /// <summary>Vertex neighbours from the triangles.</summary>
        public static List<int>[] Neighbours(ClothSimLod lod)
        {
            var result = new List<int>[lod.VertexCount];
            for (int i = 0; i < result.Length; i++) result[i] = new List<int>(6);
            void Link(int a, int b)
            {
                if (!result[a].Contains(b)) result[a].Add(b);
                if (!result[b].Contains(a)) result[b].Add(a);
            }
            for (int t = 0; t + 2 < lod.triangles.Length; t += 3)
            {
                Link(lod.triangles[t], lod.triangles[t + 1]);
                Link(lod.triangles[t + 1], lod.triangles[t + 2]);
                Link(lod.triangles[t + 2], lod.triangles[t]);
            }
            return result;
        }

        /// <summary>Moves each value towards the mean of its neighbours. <paramref name="mask"/> limits the vertices (null = all).</summary>
        public static void Smooth(ClothSimLod lod, int target, float strength, IReadOnlyList<float> mask = null,
            List<int>[] neighbours = null)
        {
            var values = lod.GetOrAddMap(target, 0).values;
            var source = (float[])values.Clone();
            neighbours = neighbours ?? Neighbours(lod);
            for (int i = 0; i < values.Length; i++)
            {
                float w = strength * (mask == null ? 1 : mask[i]);
                if (w <= 0 || neighbours[i].Count == 0) continue;
                float sum = 0;
                foreach (int n in neighbours[i]) sum += source[n];
                values[i] = Clamp(target, Mathf.Lerp(source[i], sum / neighbours[i].Count, Mathf.Clamp01(w)));
            }
        }

        /// <summary>A linear ramp from <paramref name="a"/> (value va) to <paramref name="b"/> (value vb), component space.</summary>
        public static void Gradient(ClothSimLod lod, int target, Vector3 a, float va, Vector3 b, float vb)
        {
            var values = lod.GetOrAddMap(target, 0).values;
            var d = b - a;
            float length = Mathf.Max(1e-10f, d.sqrMagnitude);
            for (int i = 0; i < values.Length; i++)
                values[i] = Clamp(target, Mathf.Lerp(va, vb, Vector3.Dot(lod.positions[i] - a, d) / length));
        }

        /// <summary>Brush falloff per vertex around a point: 1 in the middle, 0 at the radius.</summary>
        public static void Falloff(ClothSimLod lod, Vector3 center, float radius, float[] mask, int mirrorAxis = -1)
        {
            for (int i = 0; i < lod.VertexCount; i++)
            {
                var p = lod.positions[i];
                float d = (p - center).magnitude;
                if (mirrorAxis >= 0)
                {
                    var q = p;
                    q[mirrorAxis] = -q[mirrorAxis];
                    d = Mathf.Min(d, (q - center).magnitude);
                }
                float t = Mathf.Clamp01(1 - d / Mathf.Max(1e-6f, radius));
                mask[i] = t * t * (3 - 2 * t);
            }
        }

        /// <summary>Blends towards a value with the brush falloff.</summary>
        public static void Brush(ClothSimLod lod, int target, Vector3 center, float radius, float value, float strength,
            int mirrorAxis = -1)
        {
            var values = lod.GetOrAddMap(target, 0).values;
            var mask = new float[lod.VertexCount];
            Falloff(lod, center, radius, mask, mirrorAxis);
            for (int i = 0; i < values.Length; i++)
                if (mask[i] > 0)
                    values[i] = Clamp(target, Mathf.Lerp(values[i], value, mask[i] * strength));
        }
    }
}
