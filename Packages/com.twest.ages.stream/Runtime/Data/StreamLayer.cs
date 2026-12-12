// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>Layer and cell states, ordered: Unloaded &lt; Loaded &lt; Activated.</summary>
    public enum StreamLayerState
    {
        Unloaded = 0,
        Loaded = 1,
        Activated = 2,
    }

    /// <summary>
    /// A named group of objects that gameplay switches between states at runtime.
    /// A child layer is never more than its parent allows.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/World Streaming/Stream Layer", fileName = "Layer")]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamLayer.png")]
    public sealed class StreamLayer : ScriptableObject
    {
        [Tooltip("Layer name that gameplay code uses to switch the layer.")]
        public string layerName;
        [Tooltip("Parent layer; this layer is never more active than its parent allows.")]
        public StreamLayer parent;
        [Tooltip("State the layer starts in: unloaded, loaded or activated.")]
        public StreamLayerState initialState = StreamLayerState.Activated;
        [Tooltip("When layers compete, higher priority wins.")]
        public int priority;

        /// <summary>ages_name_id of <see cref="layerName"/>.</summary>
        public uint NameId => AgesCore.NameId(layerName);
    }
}
