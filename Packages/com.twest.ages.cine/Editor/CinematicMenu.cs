// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Cine.Editor
{
    internal static class CinematicMenu
    {
        [MenuItem("GameObject/AGES/Cinematics/Cinematic Player", false, 10)]
        static void CreatePlayer(MenuCommand command)
        {
            var go = new GameObject("Cinematic Player", typeof(CinematicPlayer));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Cinematic Player");
            Selection.activeObject = go;
        }
    }
}
