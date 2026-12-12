// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.UiFlow
{
    public enum UiLayerKind
    {
        Stack = 0,
        Queue = 1,
    }

    [Serializable]
    public class UiLayer
    {
        [Tooltip("Name of the layer, used to push screens onto it.")]
        public string name;
        [Tooltip("Higher is in front.")]
        public int z;
        [Tooltip("How the layer holds screens: a stack shows the newest, a queue shows them one after another.")]
        public UiLayerKind kind;
        [Tooltip("Seconds; pointer input to the layer is blocked meanwhile."), Min(0)]
        public float transitionDuration;
    }

    [CreateAssetMenu(menuName = "AGES/UI Flow/Layer Setup", fileName = "UiLayers")]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowAsset.png")]
    public class UiLayerSetup : ScriptableObject
    {
        [Tooltip("Layers screens can be pushed onto, ordered by their z value.")]
        public List<UiLayer> layers = Default();

        public static List<UiLayer> Default() => new List<UiLayer>
        {
            new UiLayer { name = "Game", z = 0 },
            new UiLayer { name = "Menu", z = 10, transitionDuration = 0.2f },
            new UiLayer { name = "Modal", z = 20, transitionDuration = 0.15f },
            new UiLayer { name = "Toast", z = 30, kind = UiLayerKind.Queue, transitionDuration = 0.2f },
        };
    }
}
