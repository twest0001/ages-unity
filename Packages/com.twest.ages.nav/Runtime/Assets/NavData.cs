// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>A cooked bake: every tile of one world, as the library wrote it.</summary>
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavAsset.png")]
    public sealed class NavData : ScriptableObject
    {
        [HideInInspector] public byte[] cooked = new byte[0];
        [Tooltip("Agent type the bake was made for.")]
        public NavAgentType agentType;
        [Tooltip("Number of navmesh tiles in the bake.")]
        public int tileCount;
        [Tooltip("Number of navmesh polygons in the bake.")]
        public int polygonCount;

        public bool IsCooked => cooked != null && cooked.Length > 0;

        /// <summary>FNV-1a of the bytes: the id the asset is registered under.</summary>
        public ulong AssetId
        {
            get
            {
                ulong h = 14695981039346656037ul;
                foreach (byte b in cooked) h = (h ^ b) * 1099511628211ul;
                return h;
            }
        }
    }
}
