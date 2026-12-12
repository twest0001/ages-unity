// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
#if AGES_CAMERA_INPUT_SYSTEM
using UnityEngine.InputSystem;
#endif

namespace Ages.Cameras
{
    /// <summary>Feeds ages.look_input and ages.move_input to a brain (values in [-1, 1]).</summary>
    [AddComponentMenu("AGES/Camera/Camera Input")]
    [UnityEngine.Icon("Packages/com.twest.ages.camera/Editor/Icons/AgesCameraComponent.png")]
    public sealed class AgesCameraInput : MonoBehaviour
    {
        [Tooltip("Camera brain that receives the look and move input.")]
        public AgesCameraBrain brain;
        [Tooltip("Set from your own script when no input action is assigned")] public Vector2 look, move;
#if AGES_CAMERA_INPUT_SYSTEM
        [Tooltip("Input actions that supply look and move values; when set, they replace the script-set values.")]
        public InputActionReference lookAction, moveAction;

        void OnEnable()
        {
            if (lookAction) lookAction.action.Enable();
            if (moveAction) moveAction.action.Enable();
        }
#endif

        void LateUpdate()
        {
            if (!brain) return;
            Vector2 l = look, m = move;
#if AGES_CAMERA_INPUT_SYSTEM
            if (lookAction) l = lookAction.action.ReadValue<Vector2>();
            if (moveAction) m = moveAction.action.ReadValue<Vector2>();
#endif
            brain.SetVector2(AgesCameraH.AGES_CAMERA_VARNAME_LOOK_INPUT, Vector2.ClampMagnitude(l, 1f));
            brain.SetVector2(AgesCameraH.AGES_CAMERA_VARNAME_MOVE_INPUT, Vector2.ClampMagnitude(m, 1f));
        }
    }
}
