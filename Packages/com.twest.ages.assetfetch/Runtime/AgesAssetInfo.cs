// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AssetFetch
{
    /// <summary>What kind of thing an imported asset is. Also set as the prefab's Unity tag.</summary>
    public enum AssetCategory { Prop, Environment, Tool, Character, Vehicle }

    /// <summary>
    /// Written on the root of every prefab that Asset Fetch sets up: the category, where the asset came from and the facts the
    /// setup worked out (real size, mass, material). Other tools and game code can read it, for example to pick a sound for a
    /// metal prop or to list every tool.
    /// </summary>
    [AddComponentMenu("AGES/Asset Fetch/Asset Info")]
    [Icon("Packages/com.twest.ages.assetfetch/Editor/Icons/AgesAssetInfo.png")]
    [HelpURL("Packages/com.twest.ages.assetfetch/Documentation~/index.md")]
    public sealed class AgesAssetInfo : MonoBehaviour
    {
        [Tooltip("What kind of thing this is.")]
        public AssetCategory category;
        [Tooltip("Where the asset came from (Poly Haven, Sketchfab, ...).")]
        public string source = "";
        [Tooltip("The source's own id for the asset.")]
        public string sourceAssetId = "";
        [Tooltip("Id of the license record in Assets/AGES/Credits/licenses.json.")]
        public string licenceRecordId = "";
        [Tooltip("Real-world size in meters (width, height, depth) after setup.")]
        public Vector3 sizeMeters;
        [Tooltip("The model's size in the source file, before the scale was fixed.")]
        public Vector3 fileSizeMeters;
        [Tooltip("The scale Asset Fetch applied to the model to reach its real-world size.")]
        public float importScale = 1f;
        [Tooltip("Why that scale was chosen.")]
        public string scaleNote = "";
        [Tooltip("The largest side you set for this asset, in meters (Scale > Set); 0 when the size was worked out automatically.")]
        [Min(0f)] public float statedSizeMeters;
        [Tooltip("Mass in kilograms worked out from the size and the material.")]
        [Min(0f)] public float massKg;
        [Tooltip("What the asset is made of, from its name and tags (wood, metal, fabric, ...).")]
        public string material = "";
    }
}
