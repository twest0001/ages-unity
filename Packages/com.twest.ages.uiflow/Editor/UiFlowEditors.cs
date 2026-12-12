// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.UiFlow.EditorTools
{
    [CustomEditor(typeof(UiActionSet))]
    sealed class UiActionSetEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => UiFlowValidation.Check((UiActionSet)target);
    }

    [CustomEditor(typeof(UiGlyphSet))]
    sealed class UiGlyphSetEditor : AgesInspector { }

    [CustomEditor(typeof(UiLayerSetup))]
    sealed class UiLayerSetupEditor : AgesInspector { }

    [CustomEditor(typeof(UiScreenAsset))]
    sealed class UiScreenAssetEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => UiFlowValidation.Check((UiScreenAsset)target);
    }

    [CustomEditor(typeof(AgesUiFlowPlayer))]
    sealed class AgesUiFlowPlayerEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => UiFlowValidation.Check((AgesUiFlowPlayer)target);
    }

    [CustomEditor(typeof(AgesScreen))]
    sealed class AgesScreenEditor : AgesInspector { }

    [CustomEditor(typeof(AgesActionBinding))]
    sealed class AgesActionBindingEditor : AgesInspector { }

    [CustomEditor(typeof(AgesVisibleForInput))]
    sealed class AgesVisibleForInputEditor : AgesInspector { }

    static class UiFlowMenus
    {
        public static UiAction BackAction(string name) => new UiAction
        {
            name = name,
            displayName = "Back",
            isBack = true,
            keys = new List<UiActionKey>
            {
                new UiActionKey { key = UiKeys.Escape, inputType = UiInputType.KeyboardAndMouse },
                new UiActionKey { key = UiKeys.PadEast, inputType = UiInputType.Gamepad },
            },
        };

        [MenuItem("GameObject/AGES/UI Flow/Player", false, 10)]
        static void CreatePlayer(MenuCommand command)
        {
            var go = new GameObject("UI Flow Player");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<UIDocument>();
            go.AddComponent<AgesUiFlowPlayer>();
            Undo.RegisterCreatedObjectUndo(go, "Create UI Flow Player");
            Selection.activeGameObject = go;
        }
    }
}
