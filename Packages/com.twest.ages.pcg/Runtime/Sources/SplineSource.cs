// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if AGES_PCG_SPLINES
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Splines;

namespace Ages.Pcg
{
    /// <summary>One spline of a spline container (rivers, roads, fences).</summary>
    [AddComponentMenu("AGES/Procedural Graph/Spline Source")]
    [RequireComponent(typeof(SplineContainer))]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/SplineSource.png")]
    public sealed unsafe class SplineSource : ProceduralSource
    {
        [Min(0)] public int splineIndex;

        int _hash;

        Spline Spline
        {
            get
            {
                var container = GetComponent<SplineContainer>();
                return container != null && splineIndex < container.Splines.Count ? container.Splines[splineIndex] : null;
            }
        }

        // Knot edits do not move the transform: compare the knots themselves.
        public override void Poll()
        {
            base.Poll();
            var s = Spline;
            int h = 0;
            if (s != null)
            {
                h = s.Count * 2 + (s.Closed ? 1 : 0);
                for (int i = 0; i < s.Count; i++)
                {
                    var k = s[i];
                    h = unchecked(h * 31 + (int)math.hash(new float4x3(
                        new float4(k.Position, (int)s.GetTangentMode(i)), new float4(k.TangentIn, 0), new float4(k.TangentOut, 0))));
                    h = unchecked(h * 31 + (int)math.hash(k.Rotation.value));
                }
            }
            if (h == _hash) return;
            _hash = h;
            MarkDirty();
        }

        public override void Push(PushContext context)
        {
            var s = Spline;
            if (s == null || s.Count < 2) return;
            int count = s.Count;
            int curves = s.Closed ? count : count - 1;
            var points = new NativeArray<AgesPcgSplinePoint>(count, Allocator.Temp);
            for (int i = 0; i < count; i++)
            {
                var knot = s[i];
                // The curves hold the tangents the container actually evaluates
                // (automatic and linear modes included): Bezier -> Hermite is 3x.
                float3 leave, arrive;
                bool hasOut = i < curves, hasIn = i > 0 || s.Closed;
                var outCurve = hasOut ? s.GetCurve(i) : default;
                var inCurve = hasIn ? s.GetCurve((i + count - 1) % count) : default;
                leave = hasOut ? 3 * (outCurve.P1 - outCurve.P0) : 3 * (inCurve.P3 - inCurve.P2);
                arrive = hasIn ? 3 * (inCurve.P3 - inCurve.P2) : leave;
                var r = knot.Rotation.value;
                points[i] = new AgesPcgSplinePoint
                {
                    position = D(knot.Position),
                    arrive_tangent = D(arrive),
                    leave_tangent = D(leave),
                    rotation = new AgesPcgDquat { x = r.x, y = r.y, z = r.z, w = r.w },
                    scale = new AgesPcgDvec3 { x = 1, y = 1, z = 1 },
                    interp = AgesPcgH.AGES_PCG_INTERP_CURVE,
                };
            }
            var desc = new AgesPcgSplineDesc
            {
                size = (uint)sizeof(AgesPcgSplineDesc),
                version = AgesPcgH.AGES_PCG_SPLINE_DESC_VERSION,
                point_count = (uint)count,
                closed = s.Closed ? 1u : 0u,
                points = (AgesPcgSplinePoint*)points.GetUnsafePtr(),
            };
            context.Set(AgesPcgH.AGES_PCG_SOURCE_SPLINE, &desc,
                        context.Transform(transform.position, transform.rotation, transform.lossyScale));
            points.Dispose();
        }

        static AgesPcgDvec3 D(float3 v) => new AgesPcgDvec3 { x = v.x, y = v.y, z = v.z };
    }
}
#endif
