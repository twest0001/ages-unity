// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Sdf
{
    /// <summary>Places a baked mesh distance field in the world at this transform.</summary>
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Distance Fields/Distance Field Occluder")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.sdf/Editor/Icons/AgesSdfComponent.png")]
    public sealed class SdfOccluder : MonoBehaviour
    {
        [Tooltip("Mesh distance field that this object casts shadows and occlusion with.")]
        [SerializeField] SdfMeshAsset asset;
        [Tooltip("Rarely moves: kept in the mostly-static layer of the global field.")]
        public bool isStatic = true;
        [Tooltip("Cast shadows from this object using its distance field.")]
        public bool castShadow = true;
        [Tooltip("Cast ambient occlusion from this object using its distance field.")]
        public bool castAmbientOcclusion = true;
        [Tooltip("Meters the surface is pulled in for self shadowing.")]
        [Min(0f)] public float selfShadowBias;

        static readonly List<SdfOccluder> s_All = new List<SdfOccluder>();
        /// <summary>Every enabled occluder.</summary>
        public static IReadOnlyList<SdfOccluder> All => s_All;

        public SdfMeshAsset Asset { get => asset; set => asset = value; }

        void OnEnable() => s_All.Add(this);
        void OnDisable() => s_All.Remove(this);

        void OnDrawGizmosSelected()
        {
            if (asset == null || !asset.HasData) return;
            var bounds = asset.Bounds;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.color = new Color(0.2f, 0.8f, 1f, 0.8f);
            Gizmos.DrawWireCube(bounds.center, bounds.size);
        }
    }
}
