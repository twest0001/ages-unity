// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    [AddComponentMenu("AGES/Physics/AGES Box Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Box.png")]
    public sealed class AgesBoxCollider : AgesCollider
    {
        public Vector3 size = Vector3.one;

        internal override void AppendShapes(ShapeBuilder builder)
        {
            var t = transform;
            builder.Box(t.TransformPoint(center), t.rotation, Vector3.Scale(size, t.lossyScale).Abs() * 0.5f, Style(builder));
        }
    }
}
