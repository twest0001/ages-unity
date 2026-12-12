// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>Points from a point set asset and/or from this object's child transforms.</summary>
    [AddComponentMenu("AGES/Procedural Graph/Point Set Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/PointSetSource.png")]
    public sealed unsafe class PointSetSource : ProceduralSource
    {
        public ProceduralPointSet pointSet;
        [Tooltip("Each child transform is also a point.")]
        public bool childTransforms = true;
        [Tooltip("Half size of every point's box.")]
        public float pointExtent = 0.5f;

        int _setVersion;
        int _childHash;

        public override void Poll()
        {
            base.Poll();
            int version = pointSet != null ? pointSet.Version : 0;
            int hash = childTransforms ? ChildHash() : 0;
            if (version == _setVersion && hash == _childHash) return;
            _setVersion = version;
            _childHash = hash;
            MarkDirty();
        }

        int ChildHash()
        {
            int h = transform.childCount;
            for (int i = 0; i < transform.childCount; i++)
                h = h * 31 + transform.GetChild(i).localToWorldMatrix.GetHashCode();
            return h;
        }

        public override void Push(PushContext context)
        {
            int fromSet = pointSet != null ? pointSet.points.Count : 0;
            int fromChildren = childTransforms ? transform.childCount : 0;
            var points = new NativeArray<AgesPcgPoint>(fromSet + fromChildren, Allocator.Temp);
            int n = 0;
            for (int i = 0; i < fromSet; i++)
            {
                var p = pointSet.points[i];
                var position = transform.TransformPoint(p.position);
                var rotation = transform.rotation * Quaternion.Euler(p.rotation);
                points[n] = Point(context, position, rotation, Vector3.Scale(p.scale, transform.lossyScale), p.density, n);
                n++;
            }
            for (int i = 0; i < fromChildren; i++)
            {
                var child = transform.GetChild(i);
                points[n] = Point(context, child.position, child.rotation, child.lossyScale, 1, n);
                n++;
            }
            var desc = new AgesPcgPointsDesc
            {
                size = (uint)sizeof(AgesPcgPointsDesc),
                version = AgesPcgH.AGES_PCG_POINTS_DESC_VERSION,
                points = AgesCore.ReadView(points),
            };
            // Points are in world space; the source transform stays identity.
            context.Set(AgesPcgH.AGES_PCG_SOURCE_POINTS, &desc,
                        context.Transform(-context.Origin, Quaternion.identity, Vector3.one));
            points.Dispose();
        }

        AgesPcgPoint Point(PushContext context, Vector3 position, Quaternion rotation, Vector3 scale, float density, int index)
        {
            double e = pointExtent;
            var p = new AgesPcgPoint
            {
                transform = context.Transform(position, rotation, scale),
                bounds_min = new AgesPcgDvec3 { x = -e, y = -e, z = -e },
                bounds_max = new AgesPcgDvec3 { x = e, y = e, z = e },
                density = density,
                steepness = 0.5f,
                seed = unchecked((index + 1) * 196314165 + 907633515),
            };
            p.color[0] = p.color[1] = p.color[2] = p.color[3] = 1;
            return p;
        }
    }
}
