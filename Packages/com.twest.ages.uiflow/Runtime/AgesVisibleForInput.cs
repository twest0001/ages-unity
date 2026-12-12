// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.UiFlow
{
    /// <summary>Shows an object only for some input types.</summary>
    [AddComponentMenu("AGES/UI Flow/Visible For Input")]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowComponent.png")]
    public class AgesVisibleForInput : MonoBehaviour
    {
        [Tooltip("UI flow player whose current input type decides whether the target is shown.")]
        public AgesUiFlowPlayer player;
        [Tooltip("Object that is shown or hidden.")]
        public GameObject target;
        [Tooltip("Show the target while keyboard and mouse is the input in use.")]
        public bool keyboardAndMouse = true;
        [Tooltip("Show the target while a gamepad is the input in use.")]
        public bool gamepad = true;
        [Tooltip("Show the target while touch is the input in use.")]
        public bool touch = true;

        void OnEnable()
        {
            if (player == null) return;
            player.InputTypeChanged += Apply;
            Apply(player.InputType);
        }

        void OnDisable()
        {
            if (player != null) player.InputTypeChanged -= Apply;
        }

        void Apply(UiInputType type)
        {
            if (target == null || target == gameObject) return;
            target.SetActive(type == UiInputType.KeyboardAndMouse ? keyboardAndMouse
                : type == UiInputType.Gamepad ? gamepad : touch);
        }
    }
}
