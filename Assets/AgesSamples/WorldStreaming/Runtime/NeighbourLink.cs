// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Samples.WorldStreaming
{
    /// <summary>A serialized reference between two buildings: the splitter keeps them in one cell.</summary>
    [AddComponentMenu("AGES/Samples/World Streaming/Neighbour Link")]
    public sealed class NeighbourLink : MonoBehaviour
    {
        public GameObject neighbour;
    }
}
