// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Chooses the grid and proxy layer of a streaming unit.</summary>
    [AddComponentMenu("AGES/World Streaming/Stream Grid Override")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamGridOverride.png")]
    public sealed class StreamGridOverride : MonoBehaviour
    {
        [Tooltip("Grid index in the settings, or -1 for the default grid.")]
        public int grid = -1;
        [Tooltip("Proxy layer index, or -1 for no proxy.")]
        public int proxyLayer = -1;
    }
}
