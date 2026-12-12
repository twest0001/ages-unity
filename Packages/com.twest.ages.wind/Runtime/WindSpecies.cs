// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>Tuning of one simulation group (see ages_wind_group). Negative = class default.</summary>
    [Serializable]
    public class WindGroup
    {
        [Tooltip("Name of the simulation group.")]
        public string name = "Branches";
        [Tooltip("Bones whose name contains this text join the group. Empty matches every bone.")]
        public string boneNamePattern = "";
        [Tooltip("Treat the group as a tree trunk.")]
        public bool trunk;
        [Min(0)] public float baseFrequencyScale = 1f;
        [Min(0)] public float tipFrequencyScale = 1f;
        [Min(0)] public float baseSettlingScale = 1f;
        [Min(0)] public float tipSettlingScale = 1f;
        [Tooltip("Whole-chain bend budget in degrees. Negative = class default.")]
        public float baseMaxBendDegrees = -1f;
        [Tooltip("Largest bend of the tip in degrees; negative uses the default for the group type.")]
        public float tipMaxBendDegrees = -1f;
        [Tooltip("How quickly bending falls off toward the tip; negative uses the default.")]
        public float tipFalloffPower = -1f;
        [Tooltip("How much the frequency varies with branch length; negative uses the default.")]
        public float lengthFrequencyVariation = -1f;
        [Tooltip("Frequency of leaf flutter; negative uses the default.")]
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
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindAsset.png")]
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

        [Tooltip("Cook again when this species or its source mesh is saved or imported (editor only).")]
        public bool cookOnImport = true;

        [Header("Cooked (read only)")]
        [HideInInspector] public byte[] skeletonBlob;
        /// <summary>Hash of the inputs of the last cook; the editor cooks again when it changes.</summary>
        [HideInInspector] public string sourceHash;
        [Tooltip("Mesh drawn for each instance; set by cooking.")]
        public Mesh renderMesh;
        [Tooltip("Identifier of the cooked species; set by cooking.")]
        public ulong assetId;
        [Tooltip("Number of bones in the cooked skeleton; set by cooking.")]
        public int boneCount;
        [Tooltip("Radius in meters that holds the whole plant; set by cooking.")]
        public float boundsRadius;
        [Tooltip("Result of the last cook; set by cooking.")]
        public string cookStatus = "Not cooked";

        public bool IsCooked => skeletonBlob != null && skeletonBlob.Length > 0 && renderMesh != null && boneCount > 0;
    }
}
