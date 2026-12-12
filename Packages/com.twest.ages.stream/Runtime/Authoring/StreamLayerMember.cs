// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Puts a streaming unit into layers.</summary>
    [AddComponentMenu("AGES/World Streaming/Stream Layer Member")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamLayerMember.png")]
    public sealed class StreamLayerMember : MonoBehaviour
    {
        [Tooltip("Stream layers this object belongs to; it is shown only while they allow it.")]
        public List<StreamLayer> layers = new List<StreamLayer>();
    }
}
