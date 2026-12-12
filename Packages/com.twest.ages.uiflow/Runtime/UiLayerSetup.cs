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
        public string name;
        [Tooltip("Higher is in front.")]
        public int z;
        public UiLayerKind kind;
        [Tooltip("Seconds; pointer input to the layer is blocked meanwhile."), Min(0)]
        public float transitionDuration;
    }

    [CreateAssetMenu(menuName = "AGES/UI Flow/Layer Setup", fileName = "UiLayers")]
    public class UiLayerSetup : ScriptableObject
    {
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
