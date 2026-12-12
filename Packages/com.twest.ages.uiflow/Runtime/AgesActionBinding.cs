// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.UiFlow
{
    /// <summary>An action of the AgesScreen on the same object.</summary>
    [RequireComponent(typeof(AgesScreen))]
    [AddComponentMenu("AGES/UI Flow/Action Binding")]
    public class AgesActionBinding : MonoBehaviour
    {
        public string action;
        public bool showInActionBar = true;
        [Tooltip("Require a hold even if the key has none.")]
        public bool hold;
        public bool consumeInput = true;
        public UnityEvent onFired = new UnityEvent();

        internal void Bind(AgesUiFlowPlayer player, UiScreen screen)
        {
            if (enabled && !string.IsNullOrEmpty(action))
                player.Bind(screen, action, () => onFired.Invoke(), showInActionBar, hold, consumeInput);
        }
    }
}
