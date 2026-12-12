// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Stream;
using UnityEngine;

namespace Ages.Neighborhood.Bridges
{
    /// <summary>Makes every generated lot a World Streaming unit, optionally in a stream layer. Present only when AGES World Streaming is installed.</summary>
    static class StreamBridge
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install()
        {
            NeighborhoodHooks.LotBuilt -= OnLot;
            NeighborhoodHooks.LotBuilt += OnLot;
            NeighborhoodHooks.StreamingAvailable = true;
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor() => Install();
#endif

        static void OnLot(NeighborhoodGenerator generator, Lot lot)
        {
            if (generator == null || !generator.streamLots) return;
            if (lot.GetComponent<StreamUnit>() == null) lot.gameObject.AddComponent<StreamUnit>();
            if (generator.streamLayer is StreamLayer layer)
            {
                var member = lot.GetComponent<StreamLayerMember>();
                if (member == null) member = lot.gameObject.AddComponent<StreamLayerMember>();
                if (!member.layers.Contains(layer)) member.layers.Add(layer);
            }
        }
    }
}
