// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.IK.Editor
{
    static class IkMenus
    {
        [MenuItem("Assets/Create/AGES/IK/IK Rig", false, 300)]
        static void CreateRig()
        {
            var rig = AgesIkProfile.CreateHumanoid();
            ProjectWindowUtil.CreateAsset(rig, "Humanoid IK Rig.asset");
        }

        [MenuItem("GameObject/AGES/IK/IK Character", false, 31)]
        static void AddCharacter()
        {
            var go = Selection.activeGameObject;
            if (!go) { Debug.LogWarning("AGES IK: select the character's root object first."); return; }
            if (!go.GetComponent<AgesIkCharacter>()) Undo.AddComponent<AgesIkCharacter>(go);
        }

        [MenuItem("GameObject/AGES/IK/Grip Point", false, 32)]
        static void AddGrip()
        {
            var go = new GameObject("Grip Point", typeof(AgesGripPoint));
            if (Selection.activeTransform) go.transform.SetParent(Selection.activeTransform, false);
            Undo.RegisterCreatedObjectUndo(go, "Create grip point");
            Selection.activeGameObject = go;
        }
    }
}
