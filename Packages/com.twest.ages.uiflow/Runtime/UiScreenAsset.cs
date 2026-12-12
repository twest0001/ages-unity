// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.UiFlow
{
    public enum UiInputMode
    {
        Menu = 0,
        Game = 1,
        All = 2,
    }

    /// <summary>How a screen behaves; one asset per kind of screen.</summary>
    [CreateAssetMenu(menuName = "AGES/UI Flow/Screen", fileName = "UiScreen")]
    public class UiScreenAsset : ScriptableObject
    {
        public VisualTreeAsset template;
        [Tooltip("Name of the element that gets focus first.")]
        public string defaultFocus;

        [Header("Behaviour")]
        public bool backHandler = true;
        [Tooltip("Raise BackRequested instead of closing.")]
        public bool handleBackMyself;
        public bool showBackInActionBar = true;
        public bool modal;
        public bool noActivationFocus;
        public bool autoActivateAsChild = true;
        public int priority;

        [Header("Input")]
        public bool overrideInput = true;
        public UiInputMode inputMode = UiInputMode.Menu;
        public bool hideCursor;
        public bool lockCursor;

        internal AgesUiflowScreenDesc Desc()
        {
            uint flags = 0;
            if (backHandler) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_BACK_HANDLER;
            if (handleBackMyself) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_HOST_HANDLES_BACK;
            if (showBackInActionBar) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_BACK_IN_ACTION_BAR;
            if (autoActivateAsChild) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_AUTO_ACTIVATE;
            if (noActivationFocus) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_NO_ACTIVATION_FOCUS;
            if (modal) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_MODAL;
            if (overrideInput) flags |= AgesUiflowH.AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG;
            return new AgesUiflowScreenDesc
            {
                size = (uint)System.Runtime.InteropServices.Marshal.SizeOf<AgesUiflowScreenDesc>(),
                version = AgesUiflowH.AGES_UIFLOW_SCREEN_DESC_VERSION,
                flags = flags,
                priority = priority,
                config = new AgesUiflowInputConfig
                {
                    mode = (int)inputMode,
                    mouse_capture = lockCursor ? AgesUiflowH.AGES_UIFLOW_CAPTURE_PERMANENT : AgesUiflowH.AGES_UIFLOW_CAPTURE_NONE,
                    mouse_lock = lockCursor ? AgesUiflowH.AGES_UIFLOW_LOCK_ALWAYS : AgesUiflowH.AGES_UIFLOW_LOCK_NONE,
                    flags = hideCursor ? AgesUiflowH.AGES_UIFLOW_CONFIG_HIDE_CURSOR_DURING_CAPTURE : 0u,
                },
            };
        }
    }
}
