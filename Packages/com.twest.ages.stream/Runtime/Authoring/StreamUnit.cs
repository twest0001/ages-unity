// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Marks a subtree as one streaming object. Without it, each root GameObject is one.</summary>
    [AddComponentMenu("AGES/World Streaming/Stream Unit")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamUnit.png")]
    public sealed class StreamUnit : MonoBehaviour { }
}
