// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Destruct
{
    public enum FractureStepKind { Fracture, Cluster, Delete, Anchor }

    public enum FractureMethod
    {
        Voronoi = 1,
        Clustered = 2,
        Radial = 3,
        Brick = 4,
        Planes = 5,
        Slices = 6,
    }

    /// <summary>One operation of a recipe. Only the fields of its kind and method are used.</summary>
    [Serializable]
    public sealed class FractureStep
    {
        public FractureStepKind kind = FractureStepKind.Fracture;
        public FractureMethod method = FractureMethod.Voronoi;
        public int seed = 1;
        [Tooltip("Node indices. Empty: every leaf (fracture) or the root (cluster).")] public int[] targets = Array.Empty<int>();
        [Range(2, 1024)] public int pieces = 20;
        [Min(1)] public int clusters = 5;
        [Tooltip("Clustered: how far sites stray from their cluster centre.")] public float clusterRadius = 0.25f;
        [Tooltip("Radial: centre of the rings, in mesh space.")] public Vector3 center;
        public Vector3 axis = Vector3.up;
        public float radius = 1f;
        public int radialSteps = 4;
        public int angularSteps = 8;
        [Range(0, 1)] public float jitter = 0.1f;
        public Vector3 brickSize = new Vector3(0.4f, 0.2f, 0.2f);
        public bool stackBond;
        public Vector3Int slices = new Vector3Int(2, 2, 2);
    }

    /// <summary>
    /// How a collection is made from its source mesh. Replaying the same recipe on
    /// the same mesh gives the same bytes, so only the recipe is authored data.
    /// </summary>
    [Serializable]
    public sealed class FractureRecipe
    {
        public List<FractureStep> steps = new List<FractureStep> { new FractureStep() };
    }

    /// <summary>Overrides of the library's default cook settings. Zero keeps the default.</summary>
    [Serializable]
    public sealed class DestructCookSettings
    {
        [Tooltip("kg/m³. 0: 2500.")] public float density;
        [Tooltip("Impulse (N·s) that releases a piece, from the first level down. Empty: the 5.9 defaults.")]
        public float[] thresholds = Array.Empty<float>();
        [Tooltip("Share of the excess passed to connected pieces. Negative: the default.")] public float breakFactor = -1f;
        public bool removeOnSleep;
        public bool removeOnBreak;
        [Tooltip("Seconds asleep before removal, min and max.")] public Vector2 sleepTime = new Vector2(5, 10);
        [Tooltip("Seconds after breaking before removal, min and max.")] public Vector2 breakTime = new Vector2(5, 10);
        [Tooltip("Seconds a piece takes to shrink away, min and max.")] public Vector2 removalDuration = new Vector2(2.5f, 5);
    }
}
