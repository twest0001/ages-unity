// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    [AddComponentMenu("AGES/Physics/AGES Capsule Collider")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Capsule.png")]
    public sealed class AgesCapsuleCollider : AgesCollider
    {
        [Min(0)] public float radius = 0.5f;
        [Min(0), Tooltip("Total height including the two round caps.")] public float height = 2f;
        [Tooltip("The local axis the capsule runs along.")] public Axis direction = Axis.Y;

        public enum Axis { X, Y, Z }

        public Vector3 AxisVector => direction == Axis.X ? Vector3.right : direction == Axis.Y ? Vector3.up : Vector3.forward;

        /// <summary>World radius and half segment length, scaled the way Unity scales its capsule.</summary>
        public void WorldSize(out float worldRadius, out float halfSegment)
        {
            var s = transform.lossyScale.Abs();
            int d = (int)direction;
            worldRadius = radius * Mathf.Max(s[(d + 1) % 3], s[(d + 2) % 3]);
            halfSegment = Mathf.Max(0f, height * s[d] * 0.5f - worldRadius);
        }

        internal override void AppendShapes(ShapeBuilder builder)
        {
            WorldSize(out float r, out float half);
            builder.Capsule(transform.TransformPoint(center), transform.rotation, AxisVector, half, r, Style(builder));
        }
    }
}
