// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Cameras.Editor
{
    static class CameraMenus
    {
        [MenuItem("GameObject/AGES/Camera/Camera Brain", false, 10)]
        static void AddBrain()
        {
            var camera = Camera.main;
            if (!camera)
            {
                var go = new GameObject("AGES Camera", typeof(Camera));
                Undo.RegisterCreatedObjectUndo(go, "Create AGES camera");
                camera = go.GetComponent<Camera>();
            }
            if (!camera.GetComponent<AgesCameraBrain>()) Undo.AddComponent<AgesCameraBrain>(camera.gameObject);
            Selection.activeGameObject = camera.gameObject;
        }

        [MenuItem("GameObject/AGES/Camera/Camera Subject", false, 11)]
        static void AddSubject()
        {
            var go = Selection.activeGameObject;
            if (!go)
            {
                go = new GameObject("Camera Subject");
                Undo.RegisterCreatedObjectUndo(go, "Create camera subject");
            }
            var subject = go.GetComponent<AgesCameraSubject>();
            if (!subject) subject = Undo.AddComponent<AgesCameraSubject>(go);
            if (!subject.brain)
            {
                Undo.RecordObject(subject, "Assign camera brain");
                subject.brain = Object.FindAnyObjectByType<AgesCameraBrain>();
            }
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/Camera/Shake Emitter", false, 12)]
        static void AddEmitter(MenuCommand command)
        {
            var go = new GameObject("Shake Emitter", typeof(AgesCameraShakeEmitter));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create shake emitter");
            Selection.activeGameObject = go;
        }
    }
}
