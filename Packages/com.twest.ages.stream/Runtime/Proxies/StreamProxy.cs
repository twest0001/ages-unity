// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>
    /// A baked proxy: an inactive child of its proxy cell's root. The world shows it
    /// while the source cell is not visible.
    /// </summary>
    [AddComponentMenu("AGES/World Streaming/Stream Proxy")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamProxy.png")]
    public sealed class StreamProxy : MonoBehaviour
    {
        [Tooltip("Index in StreamingLayout.proxies.")]
        public int proxyIndex;
    }
}
