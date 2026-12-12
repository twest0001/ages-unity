// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Sockets.Editor
{
    internal static class SocketMenus
    {
        public const string Package = "com.twest.ages.sockets";

        [MenuItem("GameObject/AGES/Interaction Sockets/Socket", false, 10)]
        [AgesPreset(Package, "Interaction Sockets", "Socket", Order = 0, Description = "An empty attach point of type generic on a new object.")]
        public static void CreateSocket()
        {
            var go = new GameObject("Socket");
            GameObjectUtility.SetParentAndAlign(go, Selection.activeGameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Socket");
            SocketTypes.Add(go, "generic");
            Selection.activeGameObject = go;
        }

        [MenuItem("CONTEXT/InteractionSocket/AGES/Open Socket Browser")]
        static void OpenBrowser(MenuCommand _) => SocketBrowserWindow.Open();
    }
}
