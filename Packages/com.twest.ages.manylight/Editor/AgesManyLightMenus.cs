// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Creating many-lights sources, and converting Unity lights into them.
using UnityEditor;
using UnityEngine;

namespace Ages.ManyLight.Editor
{
    static class AgesManyLightMenus
    {
        const string Create = "GameObject/AGES/Many Lights/";

        [MenuItem(Create + "Point Light", false, 10)]
        static void Point(MenuCommand command) => Add(command, "Point Light", AgesManyLightType.Point);

        [MenuItem(Create + "Spot Light", false, 11)]
        static void Spot(MenuCommand command) => Add(command, "Spot Light", AgesManyLightType.Spot);

        [MenuItem(Create + "Rect Light", false, 12)]
        static void Rect(MenuCommand command) => Add(command, "Rect Light", AgesManyLightType.Rect);

        static void Add(MenuCommand command, string name, AgesManyLightType type)
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<AgesManyLightSource>().type = type;
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
        }

        /// <summary>Converts the Unity lights of the open scenes, with a progress bar and one Undo step.</summary>
        [MenuItem("Tools/AGES/Many Lights/Convert Unity Lights")]
        static void Convert() => AgesLightConverter.ConvertOpenScenes();

        // No confirmation box (docs/EDITOR-UX.md rule 15): a copy of every changed scene is kept and the Undo command below
        // restores them, so the command runs at once and says how to take it back.
        [MenuItem("Tools/AGES/Many Lights/Convert Unity Lights In All Scenes")]
        static void ConvertProject()
        {
            AgesProjectLightConverter.ConvertProject();
            const string note = "Converted the lights of every scene. A copy of each changed scene is kept: Tools > AGES > Many Lights > Undo Convert In All Scenes restores them.";
            Debug.Log("[ages:manylight] " + note);
            if (!Application.isBatchMode && SceneView.lastActiveSceneView != null)
                SceneView.lastActiveSceneView.ShowNotification(new GUIContent(note), 8);
        }

        [MenuItem("Tools/AGES/Many Lights/Undo Convert In All Scenes")]
        static void UndoConvertProject() => AgesProjectLightConverter.RestoreBackup();

        [MenuItem("Tools/AGES/Many Lights/Undo Convert In All Scenes", true)]
        static bool CanUndoConvertProject() => AgesProjectLightConverter.HasBackup;
    }
}
