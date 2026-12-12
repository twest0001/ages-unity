// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    [AddComponentMenu("AGES/Physics/AGES Sphere Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Sphere.png")]
    public sealed class AgesSphereCollider : AgesCollider
    {
        [Min(0)] public float radius = 0.5f;

        public float WorldRadius
        {
            get
            {
                var s = transform.lossyScale.Abs();
                return radius * Mathf.Max(s.x, s.y, s.z);
            }
        }

        internal override void AppendShapes(ShapeBuilder builder) =>
            builder.Sphere(transform.TransformPoint(center), WorldRadius, Style(builder));
    }
}
