// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>
    /// Lets other AGES packages react to what the kit builds. The World Streaming bridge marks every lot as a streaming unit;
    /// the Procedural Graph bridge adds a yard scatter generator. Both are optional.
    /// </summary>
    public static class NeighborhoodHooks
    {
        /// <summary>Raised for each lot right after it is built (generator, lot object).</summary>
        public static Action<NeighborhoodGenerator, Lot> LotBuilt;

        /// <summary>True when the World Streaming bridge is installed.</summary>
        public static bool StreamingAvailable;

        /// <summary>True when the Procedural Graph bridge is installed.</summary>
        public static bool ProceduralAvailable;
    }
}
