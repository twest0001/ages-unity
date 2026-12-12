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
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowAsset.png")]
    public class UiScreenAsset : ScriptableObject
    {
        [Tooltip("UI Toolkit template that is shown for this screen.")]
        public VisualTreeAsset template;
        [Tooltip("Name of the element that gets focus first.")]
        public string defaultFocus;

        [Header("Behaviour")]
        [Tooltip("Let this screen handle the back action itself by closing.")]
        public bool backHandler = true;
        [Tooltip("Raise BackRequested instead of closing.")]
        public bool handleBackMyself;
        [Tooltip("Show the back action in the action bar while this screen is active.")]
        public bool showBackInActionBar = true;
        [Tooltip("Block the layers below from becoming active while this screen is shown.")]
        public bool modal;
        [Tooltip("Do not give this screen focus when it activates.")]
        public bool noActivationFocus;
        [Tooltip("Activate automatically when attached as a child of another screen.")]
        public bool autoActivateAsChild = true;
        [Tooltip("Order among sibling screens; higher is preferred when choosing the active one.")]
        public int priority;

        [Header("Input")]
        [Tooltip("Apply this screen's input settings when it is active, instead of keeping the current ones.")]
        public bool overrideInput = true;
        [Tooltip("Input mode while the screen is active: menu, game, or all.")]
        public UiInputMode inputMode = UiInputMode.Menu;
        [Tooltip("Hide the cursor while the mouse is captured.")]
        public bool hideCursor;
        [Tooltip("Lock the cursor to the screen while the screen is active.")]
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
