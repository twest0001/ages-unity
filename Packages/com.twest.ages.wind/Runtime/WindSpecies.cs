// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>Tuning of one simulation group (see ages_wind_group). Negative = class default.</summary>
    [Serializable]
    public class WindGroup
    {
        public string name = "Branches";
        [Tooltip("Bones whose name contains this text join the group. Empty matches every bone.")]
        public string boneNamePattern = "";
        public bool trunk;
        [Min(0)] public float baseFrequencyScale = 1f;
        [Min(0)] public float tipFrequencyScale = 1f;
        [Min(0)] public float baseSettlingScale = 1f;
        [Min(0)] public float tipSettlingScale = 1f;
        [Tooltip("Whole-chain bend budget in degrees. Negative = class default.")]
        public float baseMaxBendDegrees = -1f;
        public float tipMaxBendDegrees = -1f;
        public float tipFalloffPower = -1f;
        public float lengthFrequencyVariation = -1f;
        public float flutterFrequency = -1f;
        [Min(0)] public float windResponseScale = 1f;
        [Min(0)] public float stiffnessCompensationScale = 1f;

        internal AgesWindGroup ToNative()
        {
            return new AgesWindGroup
            {
                flags = trunk ? AgesWindH.AGES_WIND_GROUP_TRUNK : 0u,
                base_frequency_scale = baseFrequencyScale,
                tip_frequency_scale = tipFrequencyScale,
                base_settling_scale = baseSettlingScale,
                tip_settling_scale = tipSettlingScale,
                base_max_bend_rad = baseMaxBendDegrees < 0f ? -1f : baseMaxBendDegrees * Mathf.Deg2Rad,
                tip_max_bend_rad = tipMaxBendDegrees < 0f ? -1f : tipMaxBendDegrees * Mathf.Deg2Rad,
                tip_falloff_power = tipFalloffPower,
                length_frequency_variation = lengthFrequencyVariation,
                flutter_frequency = flutterFrequency,
                wind_response_scale = windResponseScale,
                stiffness_compensation_scale = stiffnessCompensationScale,
            };
        }
    }

    /// <summary>
    /// A plant the wind moves: its source mesh, group tuning and the cooked
    /// skeleton the library simulates. Cook it from the inspector.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Wind/Wind Species", fileName = "WindSpecies")]
    public class WindSpecies : ScriptableObject
    {
        [Header("Source")]
        [Tooltip("A prefab with a SkinnedMeshRenderer.")]
        public GameObject skinnedPrefab;
        [Tooltip("Used when there is no skinned prefab: bones are built up the local Y axis.")]
        public Mesh grassMesh;
        [Range(2, 16)] public int grassBones = 4;
        [Min(1)] public float woodDensity = 700f;
        [Min(0)] public float leafArealDensity = 0.6f;

        [Header("Simulation")]
        public WindGroup[] groups =
        {
            new WindGroup { name = "Trunk", boneNamePattern = "trunk", trunk = true },
            new WindGroup(),
        };
        [Tooltip("Instances that can move on their own at once. 0 = the library default.")]
        [Min(0)] public int maxActiveTracks;

        [Header("Cooked (read only)")]
        [HideInInspector] public byte[] skeletonBlob;
        public Mesh renderMesh;
        public ulong assetId;
        public int boneCount;
        public float boundsRadius;
        public string cookStatus = "Not cooked";

        public bool IsCooked => skeletonBlob != null && skeletonBlob.Length > 0 && renderMesh != null && boneCount > 0;
    }
}
