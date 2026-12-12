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
        [Tooltip("What the step does: fracture pieces, group them into clusters, delete nodes, or anchor them.")]
        public FractureStepKind kind = FractureStepKind.Fracture;
        [Tooltip("Fracture pattern used by fracture steps: Voronoi, clustered, radial, brick, planes or slices.")]
        public FractureMethod method = FractureMethod.Voronoi;
        [Tooltip("Random seed; the same seed on the same mesh gives the same pieces.")]
        public int seed = 1;
        [Tooltip("Node indices. Empty: every leaf (fracture) or the root (cluster).")] public int[] targets = Array.Empty<int>();
        [Tooltip("Number of pieces to make; more pieces are smaller and cost more to simulate.")]
        [Range(2, 1024)] public int pieces = 20;
        [Tooltip("Number of clusters the pieces are grouped into.")]
        [Min(1)] public int clusters = 5;
        [Tooltip("Clustered: how far sites stray from their cluster center.")] public float clusterRadius = 0.25f;
        [Tooltip("Radial: center of the rings, in mesh space.")] public Vector3 center;
        [Tooltip("Axis the radial rings are built around, in mesh space.")]
        public Vector3 axis = Vector3.up;
        [Tooltip("Radial: radius of the outermost ring, in mesh space units.")]
        public float radius = 1f;
        [Tooltip("Radial: number of rings from the center outward.")]
        public int radialSteps = 4;
        [Tooltip("Radial: number of sectors around the axis.")]
        public int angularSteps = 8;
        [Tooltip("Random offset applied to the cut positions, 0 to 1; higher is less regular.")]
        [Range(0, 1)] public float jitter = 0.1f;
        [Tooltip("Brick: size of one brick in each axis, in mesh space units.")]
        public Vector3 brickSize = new Vector3(0.4f, 0.2f, 0.2f);
        [Tooltip("Brick: offset alternate rows so the bricks overlap like a wall.")]
        public bool stackBond;
        [Tooltip("Slices: number of cuts along each axis.")]
        public Vector3Int slices = new Vector3Int(2, 2, 2);
    }

    /// <summary>
    /// How a collection is made from its source mesh. Replaying the same recipe on
    /// the same mesh gives the same bytes, so only the recipe is authored data.
    /// </summary>
    [Serializable]
    public sealed class FractureRecipe
    {
        [Tooltip("Fracture, cluster, delete and anchor operations, applied in order.")]
        public List<FractureStep> steps = new List<FractureStep> { new FractureStep() };
    }

    /// <summary>What a collection is made of: starting values for its cook settings.</summary>
    public enum DestructMaterialPreset
    {
        [Tooltip("The library's defaults (or the values set below).")] Custom = 0,
        [Tooltip("Planks and beams: light, takes several hits before it splinters.")] Wood = 1,
        [Tooltip("Panes: breaks easily, cracks first (radial cracks), shatters all at once.")] Glass = 2,
        [Tooltip("Walls: heavy and strong, crumbles hit by hit.")] Brick = 3,
        [Tooltip("Panels and roofing sheet: very strong, gives way only after much damage.")] SheetMetal = 4,
        [Tooltip("Roof shingles: light, come off one by one, wind wears them down.")] Shingles = 5,
    }

    /// <summary>Cook values of the material presets. A field left at its default in the settings takes the preset's value.</summary>
    public static class DestructMaterialPresets
    {
        public struct Values
        {
            public float density;          // kg/m³
            public float[] thresholds;     // N·s, from the first level down
            public float breakFactor;      // share of the excess passed on
            public float crackRatio;       // 0: no cracks
            public bool hitPoints;         // strain adds up over hits
        }

        public static Values For(DestructMaterialPreset preset)
        {
            switch (preset)
            {
                case DestructMaterialPreset.Wood:
                    return new Values { density = 600, thresholds = new[] { 3000f, 400f, 60f }, breakFactor = 0.5f, hitPoints = true };
                case DestructMaterialPreset.Glass:
                    return new Values { density = 2500, thresholds = new[] { 300f, 60f, 10f }, breakFactor = 1f, crackRatio = 0.35f };
                case DestructMaterialPreset.Brick:
                    return new Values { density = 1900, thresholds = new[] { 8000f, 1200f, 150f }, breakFactor = 0.4f, hitPoints = true };
                case DestructMaterialPreset.SheetMetal:
                    return new Values { density = 7850, thresholds = new[] { 20000f, 3000f, 400f }, breakFactor = 0.1f, hitPoints = true };
                case DestructMaterialPreset.Shingles:
                    return new Values { density = 1200, thresholds = new[] { 600f, 120f, 20f }, breakFactor = 0.1f, hitPoints = true };
                default:
                    return new Values { breakFactor = -1f };
            }
        }
    }

    /// <summary>Overrides of the library's default cook settings. Zero keeps the default (or the preset's value).</summary>
    [Serializable]
    public sealed class DestructCookSettings
    {
        [Tooltip("What it is made of: sets density, thresholds, spread, cracks and hit points for any of them left at their default here.")]
        public DestructMaterialPreset preset;
        [Tooltip("kg/m³. 0: the preset's, or 2500.")] public float density;
        [Tooltip("Impulse (N·s) that releases a piece, from the first level down. Empty: the 5.9 defaults.")]
        public float[] thresholds = Array.Empty<float>();
        [Tooltip("Share of the excess passed to connected pieces. Negative: the default.")] public float breakFactor = -1f;
        [Tooltip("Remove pieces after they have fallen asleep.")]
        public bool removeOnSleep;
        [Tooltip("Remove pieces a while after they break off.")]
        public bool removeOnBreak;
        [Tooltip("Seconds asleep before removal, min and max.")] public Vector2 sleepTime = new Vector2(5, 10);
        [Tooltip("Seconds after breaking before removal, min and max.")] public Vector2 breakTime = new Vector2(5, 10);
        [Tooltip("Seconds a piece takes to shrink away, min and max.")] public Vector2 removalDuration = new Vector2(2.5f, 5);
        [Min(0), Tooltip("Multiplies AGES Physics' sleep thresholds for the pieces: above 1 they fall asleep sooner. 0: 1.")]
        public float sleepThresholdScale;
        [Range(0, 0.99f), Tooltip("A piece strained past this share of its threshold cracks (stays, drawn slightly apart, onCracked) before it breaks. 0: the preset's (Glass), else no cracks.")]
        public float crackRatio;
        [Tooltip("Hit points: strain adds up over hits and the sum breaks a piece. Off: the preset's choice; on: always.")]
        public bool hitPoints;

        /// <summary>The values cooked: these settings, with the preset filling what is left at its default.</summary>
        public DestructMaterialPresets.Values Resolved()
        {
            var v = DestructMaterialPresets.For(preset);
            if (density > 0) v.density = density;
            if (thresholds != null && thresholds.Length > 0) v.thresholds = thresholds;
            if (breakFactor >= 0) v.breakFactor = breakFactor;
            if (crackRatio > 0) v.crackRatio = crackRatio;
            v.hitPoints |= hitPoints;
            return v;
        }
    }

    /// <summary>
    /// Another mesh fractured with the source as one collection: a compound (a mailbox
    /// on its post, a tree's trunk and crown). Each closed solid of the combined mesh
    /// becomes a part under the root, so recipe steps can target parts.
    /// </summary>
    [Serializable]
    public sealed class DestructSourcePart
    {
        [Tooltip("Closed mesh of this part.")] public Mesh mesh;
        [Tooltip("Placement in the source mesh's space.")] public Vector3 position;
        [Tooltip("Placement in the source mesh's space.")] public Quaternion rotation = Quaternion.identity;
        [Tooltip("Placement in the source mesh's space.")] public Vector3 scale = Vector3.one;
        [Tooltip("One material per submesh of this part. Empty: the collection's first material.")]
        public Material[] materials = Array.Empty<Material>();

        public Matrix4x4 Matrix => Matrix4x4.TRS(position, rotation, scale);
    }
}
