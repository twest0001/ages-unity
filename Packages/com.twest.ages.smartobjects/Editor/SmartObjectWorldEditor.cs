// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.SmartObjects.EditorTools
{
    [CustomEditor(typeof(SmartObjectWorld))]
    public sealed class SmartObjectWorldEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            root.Add(new PropertyField(serializedObject.FindProperty("tagRegistry")));
            root.Add(new PropertyField(serializedObject.FindProperty("cellSize"), "Cell size (m)"));
            var live = new Label();
            root.Add(live);
            root.Add(new Button(() => SmartObjectDebuggerWindow.Open()) { text = "Open Smart Object Debugger" });

            void Update()
            {
                if (target == null) return;
                var world = (SmartObjectWorld)target;
                live.text = world.IsCreated ? $"World created, {world.Objects.Count} objects registered."
                                            : "The world is created in Play Mode.";
            }
            root.schedule.Execute(Update).Every(500);
            Update();
            return root;
        }

        [MenuItem("GameObject/AGES/Smart Objects/Smart Object World", false, 10)]
        static void Create(MenuCommand command)
        {
            var go = new GameObject("Smart Object World");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create smart object world");
            Undo.AddComponent<SmartObjectWorld>(go);
            Selection.activeGameObject = go;
        }
    }
}
