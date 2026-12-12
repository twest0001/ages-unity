// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.UiFlow
{
    public enum UiInputType
    {
        KeyboardAndMouse = 0,
        Gamepad = 1,
        Touch = 2,
    }

    [Serializable]
    public class UiActionKey
    {
        [Tooltip("Canonical key name, e.g. kb/escape or pad/east.")]
        public string key;
        public UiInputType inputType;
        [Tooltip("Gamepad family this key is for (empty = any), e.g. ds or xbox.")]
        public string family;
        [Tooltip("Seconds to hold; 0 = press."), Min(0)]
        public float holdTime;
        [Tooltip("Seconds for a full bar to drain after an early release; 0 = at once."), Min(0)]
        public float rollbackTime;
    }

    [Serializable]
    public class UiAction
    {
        [Tooltip("Unique action name, e.g. Back or Confirm.")]
        public string name;
        public string displayName;
        [Tooltip("Lower comes first in the action bar.")]
        public int navPriority;
        [Tooltip("A back action is listed last in the action bar.")]
        public bool isBack;
        public List<UiActionKey> keys = new List<UiActionKey>();
    }

    /// <summary>The actions screens can bind, and the keys of each.</summary>
    [CreateAssetMenu(menuName = "AGES/UI Flow/Action Set", fileName = "UiActions")]
    public class UiActionSet : ScriptableObject
    {
        public List<UiAction> actions = new List<UiAction>();
    }
}
