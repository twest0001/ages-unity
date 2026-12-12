// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Pcg;
using UnityEngine;

namespace Ages.Neighborhood.Bridges
{
    /// <summary>Adds a Procedural Graph generator to each lot when the generator has a yard graph. Present only when AGES Procedural Graph is installed.</summary>
    static class PcgBridge
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install()
        {
            NeighborhoodHooks.LotBuilt -= OnLot;
            NeighborhoodHooks.LotBuilt += OnLot;
            NeighborhoodHooks.ProceduralAvailable = true;
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor() => Install();
#endif

        static void OnLot(NeighborhoodGenerator generator, Lot lot)
        {
            if (generator == null || !(generator.yardGraph is ProceduralGraphAsset graph)) return;
            var go = new GameObject("Yard Scatter");
            go.transform.SetParent(lot.transform, false);
            var g = go.AddComponent<ProceduralGenerator>();
            g.graph = graph;
            g.size = new Vector3(lot.width, 20f, lot.depth);
            g.seed = lot.seed;
            g.generateOnLoad = true;
        }
    }
}
