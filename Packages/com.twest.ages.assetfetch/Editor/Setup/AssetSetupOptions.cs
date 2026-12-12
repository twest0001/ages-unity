// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    public enum ColliderMode { Auto, Box, Convex, Decompose, Mesh, None }
    public enum VirtualGeometryMode { Off, Auto, Always }

    /// <summary>What the automatic setup does. The defaults work for most assets; the window and the batch entry can change them.</summary>
    [Serializable]
    public sealed class AssetSetupOptions
    {
        [Tooltip("Pick the category from the name, tags and size.")]
        public bool autoCategory = true;
        public AssetCategory category = AssetCategory.Prop;
        [Tooltip("Scale to the real size the source states, or fix a model exported in cm or inches.")]
        public bool realWorldScale = true;
        [Tooltip("Largest side in meters. 0 uses the source's size or the unit check.")]
        public float sizeOverrideMeters;
        [Tooltip("Put the pivot at the center of the bottom.")]
        public bool bottomPivot = true;
        [Tooltip("Pack roughness, metal and occlusion into one mask map for URP Lit.")]
        public bool packMaskMap = true;
        [Tooltip("Two-sided materials for foliage, fabric and anything with an opacity map.")]
        public bool autoTwoSided = true;
        public bool forceTwoSided;
        [Tooltip("Add colliders.")]
        public ColliderMode colliders = ColliderMode.Auto;
        [Tooltip("Add a Rigidbody with a mass from size and material to props, tools and vehicles.")]
        public bool physics = true;
        [Tooltip("Make LODs for models with enough triangles.")]
        public bool lods = true;
        [Min(100)] public int lodMinTriangles = 600;
        [Tooltip("Auto turns on AGES virtual geometry for large static models.")]
        public VirtualGeometryMode virtualGeometry = VirtualGeometryMode.Auto;
        [Min(1000)] public int virtualGeometryMinTriangles = 20000;
        [Tooltip("Largest number of boxes a decomposed collider may use.")]
        [Range(2, 24)] public int maxColliderBoxes = 10;

        const string Key = "AGES.AssetFetch.SetupOptions";

        public static AssetSetupOptions Load()
        {
            var o = new AssetSetupOptions();
            string json = EditorPrefs.GetString(Key, "");
            if (json.Length > 0) JsonUtility.FromJsonOverwrite(json, o);
            return o;
        }

        public void Save() => EditorPrefs.SetString(Key, JsonUtility.ToJson(this));
    }
}
