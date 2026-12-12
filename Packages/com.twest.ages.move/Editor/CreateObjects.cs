// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Move.EditorTools
{
    /// <summary>GameObject > AGES > Movement.</summary>
    static class CreateObjects
    {
        [MenuItem("GameObject/AGES/Movement/Motion World", false, 10)]
        static void World(MenuCommand command)
        {
            var go = new GameObject("Motion World", typeof(AgesMotionWorld));
            Place(go, command);
        }

        [MenuItem("GameObject/AGES/Movement/Character", false, 11)]
        static void Character(MenuCommand command)
        {
            var go = new GameObject("Character", typeof(CapsuleCollider), typeof(Rigidbody));
            go.GetComponent<Rigidbody>().isKinematic = true;
            var capsule = go.GetComponent<CapsuleCollider>();
            capsule.radius = 0.35f;
            capsule.height = 1.8f;
            capsule.center = new Vector3(0, 0.9f, 0);
            var visual = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            visual.name = "Visual";
            Object.DestroyImmediate(visual.GetComponent<Collider>());
            visual.transform.SetParent(go.transform, false);
            visual.transform.localPosition = capsule.center;
            visual.transform.localScale = new Vector3(0.7f, 0.9f, 0.7f);
            var motor = go.AddComponent<AgesCharacterMotor>();
            motor.visual = visual.transform;
            Place(go, command);
            ConvertCharacterController.AssignNewSet(motor, null);
        }

        static void Place(GameObject go, MenuCommand command)
        {
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            AgesUndo.Created(go, "Create " + go.name);
            Selection.activeObject = go;
        }
    }
}
