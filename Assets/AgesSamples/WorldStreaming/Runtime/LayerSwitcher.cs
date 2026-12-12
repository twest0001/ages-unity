// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Stream;
using UnityEngine;

namespace Ages.Samples.WorldStreaming
{
    /// <summary>Play mode buttons: switch the demo's Event layer (Night follows its cap).</summary>
    [AddComponentMenu("AGES/Samples/World Streaming/Layer Switcher")]
    public sealed class LayerSwitcher : MonoBehaviour
    {
        public StreamingWorld world;
        public StreamLayer layer;

        void OnGUI()
        {
            if (world == null || layer == null || !world.IsCreated) return;
            GUILayout.BeginArea(new Rect(10, 10, 220, 100));
            GUILayout.Label($"{layer.layerName}: {world.GetLayerState(layer)}");
            if (GUILayout.Button("Activate")) world.SetLayerState(layer, StreamLayerState.Activated);
            if (GUILayout.Button("Unload")) world.SetLayerState(layer, StreamLayerState.Unloaded);
            GUILayout.EndArea();
        }
    }
}
