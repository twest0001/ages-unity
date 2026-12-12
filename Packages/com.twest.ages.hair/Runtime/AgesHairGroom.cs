// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Hair
{
    /// <summary>Source strands, cook settings and the cooked groom blob.</summary>
    [CreateAssetMenu(menuName = "AGES/Hair/Groom", fileName = "HairGroom")]
    [UnityEngine.Icon("Packages/com.twest.ages.hair/Editor/Icons/AgesHairAsset.png")]
    public sealed class AgesHairGroom : ScriptableObject
    {
        // Strand i is positions[curveOffsets[i] .. curveOffsets[i+1]), root first.
        [HideInInspector] public Vector3[] positions = Array.Empty<Vector3>();
        [HideInInspector] public int[] curveOffsets = Array.Empty<int>();
        [HideInInspector] public float[] radii = Array.Empty<float>();

        public enum GuidePoints { Four = 4, Eight = 8, Sixteen = 16, ThirtyTwo = 32 }

        [Tooltip("Number of points on each simulated guide strand; more points bend smoother but cost more.")]
        public GuidePoints pointsPerGuide = GuidePoints.Eight;
        [Tooltip("Resample render strands to this many points; 0 keeps them.")]
        [Range(0, 256)] public int pointsPerStrand;
        [Range(0.001f, 1f)] public float guideDensity = 0.1f;
        [Range(1, 65536)] public int maxGuides = 4096;
        [Range(0.001f, 1f)] public float curveDecimation = 1f;
        [Range(0.001f, 1f)] public float vertexDecimation = 1f;
        [Range(0f, 1f)] public float strandSmoothing = 0.2f;
        [Tooltip("Strand diameter when the source has no radii.")]
        [Min(0.001f)] public float thicknessMm = 0.1f;
        [Tooltip("Pick guide strands at random instead of evenly spread.")]
        public bool randomizeGuides;
        [Tooltip("Use one guide strand per rendered strand, so no strands are interpolated.")]
        public bool oneGuidePerStrand;
        [Tooltip("Random seed; the same seed gives the same guide selection.")]
        public int seed = 1;

        [SerializeField, HideInInspector] byte[] cooked;

        public byte[] Cooked => cooked;
        public int CurveCount => Mathf.Max(0, curveOffsets.Length - 1);

        public unsafe void Cook()
        {
            if (CurveCount == 0) throw new InvalidOperationException("The groom has no strands.");
            if (!HairSystem.TryOpen()) throw new InvalidOperationException(HairSystem.Error);
            var handle = HairSystem.Handle;
            handle.Complete();
            void* ctx = handle.Context;
            var api = handle.Api;

            var settings = new AgesHairCookSettings
            {
                size = (uint)sizeof(AgesHairCookSettings),
                version = AgesHairH.AGES_HAIR_COOK_VERSION,
            };
            AgesCore.Check(api.default_cook_settings(ctx, &settings), "default_cook_settings");
            settings.points_per_guide = (uint)pointsPerGuide;
            settings.points_per_strand = (uint)pointsPerStrand;
            settings.guide_density = guideDensity;
            settings.max_guides = (uint)maxGuides;
            settings.curve_decimation = curveDecimation;
            settings.vertex_decimation = vertexDecimation;
            settings.strand_smoothing = strandSmoothing;
            settings.default_thickness_mm = thicknessMm;
            settings.flags = (randomizeGuides ? AgesHairH.AGES_HAIR_COOK_RANDOMIZE_GUIDES : 0u) |
                             (oneGuidePerStrand ? AgesHairH.AGES_HAIR_COOK_UNIQUE_GUIDE : 0u);
            settings.seed = (uint)seed;

            var offsets = new uint[curveOffsets.Length];
            for (int i = 0; i < offsets.Length; i++) offsets[i] = (uint)curveOffsets[i];

            fixed (Vector3* p = positions)
            fixed (uint* o = offsets)
            fixed (float* r = radii)
            {
                var desc = new AgesHairGroomDesc
                {
                    size = (uint)sizeof(AgesHairGroomDesc),
                    version = AgesHairH.AGES_HAIR_COOK_VERSION,
                    point_count = (uint)positions.Length,
                    curve_count = (uint)CurveCount,
                    positions = (AgesVec3*)p,
                    curve_offsets = o,
                    radii = radii.Length == positions.Length ? r : null,
                };
                var d = desc;
                var s = settings;
                var pd = &d;
                var ps = &s;
                cooked = HairSystem.CollectBlob(w => api.groom_cook(ctx, pd, ps, w), "groom_cook");
            }
        }
    }
}
