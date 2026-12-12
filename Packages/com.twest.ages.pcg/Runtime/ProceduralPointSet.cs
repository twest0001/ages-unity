// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>Hand-placed points, as an asset.</summary>
    [CreateAssetMenu(menuName = "AGES/Procedural Graph/Point Set", fileName = "Point Set")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralPointSet.png")]
    public sealed class ProceduralPointSet : ScriptableObject
    {
        [Serializable]
        public struct Point
        {
            [Tooltip("Position of the point in meters.")]
            public Vector3 position;
            [Tooltip("Rotation of the point as Euler angles in degrees.")]
            public Vector3 rotation;
            [Tooltip("Scale of the point along each axis.")]
            public Vector3 scale;
            [Range(0, 1)] public float density;

            public static Point Default => new Point { scale = Vector3.one, density = 1 };
        }

        [Tooltip("Points in the set.")]
        public List<Point> points = new List<Point>();

        /// <summary>Bumped on every change; sources that read this set re-send it.</summary>
        public int Version { get; private set; }

        public void MarkDirty() => Version++;

        void OnValidate() => Version++;
    }
}
