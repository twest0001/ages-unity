// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.UiFlow
{
    /// <summary>An action of the AgesScreen on the same object.</summary>
    [RequireComponent(typeof(AgesScreen))]
    [AddComponentMenu("AGES/UI Flow/Action Binding")]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowComponent.png")]
    public class AgesActionBinding : MonoBehaviour
    {
        [Tooltip("Name of the action from the action set that this binding responds to.")]
        public string action;
        [Tooltip("Show the action in the action bar while the screen is active.")]
        public bool showInActionBar = true;
        [Tooltip("Require a hold even if the key has none.")]
        public bool hold;
        [Tooltip("Stop the input from reaching bindings that come after this one.")]
        public bool consumeInput = true;
        [Tooltip("Raised when the action fires.")]
        public UnityEvent onFired = new UnityEvent();

        internal void Bind(AgesUiFlowPlayer player, UiScreen screen)
        {
            if (enabled && !string.IsNullOrEmpty(action))
                player.Bind(screen, action, () => onFired.Invoke(), showInActionBar, hold, consumeInput);
        }
    }
}
