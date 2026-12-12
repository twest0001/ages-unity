// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.UiFlow
{
    /// <summary>Shows an object only for some input types.</summary>
    [AddComponentMenu("AGES/UI Flow/Visible For Input")]
    public class AgesVisibleForInput : MonoBehaviour
    {
        public AgesUiFlowPlayer player;
        public GameObject target;
        public bool keyboardAndMouse = true;
        public bool gamepad = true;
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
