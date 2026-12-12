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

        [MenuItem("Tools/AGES/Many Lights/Convert Unity Lights In All Scenes")]
        static void ConvertProject()
        {
            if (!Application.isBatchMode && !EditorUtility.DisplayDialog("Convert Unity lights in all scenes",
                    "Every scene under Assets is opened, its point, spot and rectangle lights are converted, and the scene is saved. " +
                    "A copy of each changed scene is kept, so Tools > AGES > Many Lights > Undo Convert In All Scenes can restore them.",
                    "Convert", "Cancel")) return;
            AgesProjectLightConverter.ConvertProject();
        }

        [MenuItem("Tools/AGES/Many Lights/Undo Convert In All Scenes")]
        static void UndoConvertProject() => AgesProjectLightConverter.RestoreBackup();

        [MenuItem("Tools/AGES/Many Lights/Undo Convert In All Scenes", true)]
        static bool CanUndoConvertProject() => AgesProjectLightConverter.HasBackup;
    }
}
