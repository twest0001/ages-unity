// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Custom.EditorTools
{
    static class CustomCharacterMenus
    {
        [MenuItem("GameObject/AGES/Custom Characters/Custom Character", false, 10)]
        static void Create(MenuCommand command)
        {
            var go = new GameObject("Custom Character");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<CustomCharacter>();
            Undo.RegisterCreatedObjectUndo(go, "Create Custom Character");
            Selection.activeGameObject = go;
        }
    }
}
