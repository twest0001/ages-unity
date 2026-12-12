// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>A box that sets the area of the walkable surface inside it, in the next bake.</summary>
    public abstract class NavVolume : MonoBehaviour
    {
        [Tooltip("Center of the box in this object's local space, in meters.")]
        public Vector3 center;
        [Tooltip("Size of the box in meters.")]
        public Vector3 size = Vector3.one;

        public abstract int AreaId { get; }

        public AgesNavAreaVolume ToVolume() => new AgesNavAreaVolume
        {
            center = transform.TransformPoint(center).ToAges(),
            half_extents = (Vector3.Scale(size, transform.lossyScale) * 0.5f).ToAges(),
            rot = transform.rotation.ToAges(),
            area = (uint)AreaId,
        };

        public Bounds WorldBounds
        {
            get
            {
                var half = Vector3.Scale(size, transform.lossyScale) * 0.5f;
                float r = half.magnitude;
                return new Bounds(transform.TransformPoint(center), new Vector3(r * 2f, half.y * 2f, r * 2f));
            }
        }
    }
}
