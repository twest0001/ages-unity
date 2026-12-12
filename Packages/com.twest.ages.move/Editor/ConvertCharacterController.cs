// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Move.EditorTools
{
    /// <summary>Turns a CharacterController object into a motor with the same shape, step and slope.</summary>
    public static class ConvertCharacterController
    {
        const string ToolMenu = "Tools/AGES/Movement/Convert CharacterController";
        const string SetFolder = "Assets/AgesMovement";

        [MenuItem(ToolMenu)]
        static void ConvertSelected()
        {
            using (AgesUndo.Group("Convert CharacterController"))
                foreach (var go in Selection.gameObjects)
                {
                    var controller = go.GetComponent<CharacterController>();
                    if (controller != null) Convert(controller);
                }
        }

        [MenuItem(ToolMenu, true)]
        static bool CanConvert() => Selection.activeGameObject != null && Selection.activeGameObject.GetComponent<CharacterController>() != null;

        [MenuItem("CONTEXT/CharacterController/Convert to AGES Character Motor")]
        static void ConvertContext(MenuCommand command)
        {
            using (AgesUndo.Group("Convert CharacterController"))
                Convert((CharacterController)command.context);
        }

        /// <summary>
        /// Adds a CapsuleCollider, a kinematic Rigidbody and a motor, then disables
        /// the controller. Without a chosen set, one is made from stepOffset and
        /// slopeLimit (saved under Assets/AgesMovement unless saveAsset is false).
        /// </summary>
        public static AgesCharacterMotor Convert(CharacterController controller, AgesMovementSet set = null, bool saveAsset = true)
        {
            var go = controller.gameObject;
            var capsule = go.GetComponent<CapsuleCollider>();
            if (capsule == null) capsule = Undo.AddComponent<CapsuleCollider>(go);
            else AgesUndo.Record(capsule, "Fit Capsule");
            capsule.direction = 1;
            capsule.radius = controller.radius;
            capsule.height = Mathf.Max(controller.height, controller.radius * 2f);
            capsule.center = controller.center;
            AgesUndo.Changed(capsule);

            var body = go.GetComponent<Rigidbody>();
            if (body == null) body = Undo.AddComponent<Rigidbody>(go);
            body.isKinematic = true;

            var motor = go.GetComponent<AgesCharacterMotor>();
            if (motor == null) motor = Undo.AddComponent<AgesCharacterMotor>(go);
            else AgesUndo.Record(motor, "Convert CharacterController");

            if (set != null) motor.movementSet = set;
            else AssignNewSet(motor, controller, saveAsset);

            AgesUndo.Record(controller, "Disable CharacterController");
            controller.enabled = false;
            AgesUndo.Changed(controller);
            AgesUndo.Changed(motor);
            return motor;
        }

        internal static void AssignNewSet(AgesCharacterMotor motor, CharacterController controller, bool saveAsset = true)
        {
            var set = ScriptableObject.CreateInstance<AgesMovementSet>();
            set.name = motor.name + " Movement";
            if (controller != null)
            {
                set.common.maxStepHeight = controller.stepOffset;
                set.common.maxWalkSlopeAngle = controller.slopeLimit;
            }
            if (saveAsset)
            {
                if (!AssetDatabase.IsValidFolder(SetFolder)) Directory.CreateDirectory(SetFolder);
                AssetDatabase.Refresh();
                string path = AssetDatabase.GenerateUniqueAssetPath($"{SetFolder}/{set.name}.asset");
                AssetDatabase.CreateAsset(set, path);
                Undo.RegisterCreatedObjectUndo(set, "Create Movement Set");
            }
            AgesUndo.Record(motor, "Assign Movement Set");
            motor.movementSet = set;
            AgesUndo.Changed(motor);
        }
    }
}
