// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Keeps the object (and its streaming unit) loaded wherever the sources are.</summary>
    [AddComponentMenu("AGES/World Streaming/Stream Always Loaded")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamAlwaysLoaded.png")]
    public sealed class StreamAlwaysLoaded : MonoBehaviour { }
}
