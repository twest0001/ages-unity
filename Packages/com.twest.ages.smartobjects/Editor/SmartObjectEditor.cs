// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.SmartObjects.EditorTools
{
    /// <summary>
    /// The component inspector: one-click setup of a missing world or template,
    /// slot handles in the Scene view (undoable), and live slot states in Play Mode.
    /// </summary>
    [CustomEditor(typeof(SmartObject))]
    [CanEditMultipleObjects]
    public sealed class SmartObjectEditor : Editor
    {
        const string EditKey = "Ages.SmartObjects.EditSlots";

        public static bool EditSlots
        {
            get => SessionState.GetBool(EditKey, false);
            set
            {
                SessionState.SetBool(EditKey, value);
                SceneView.RepaintAll();
            }
        }

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var world = new PropertyField(serializedObject.FindProperty("world"));
            var template = new PropertyField(serializedObject.FindProperty("template"));
            root.Add(world);
            var addWorld = new Button(AssignWorld) { text = "Use the scene's world (create one if there is none)" };
            root.Add(addWorld);
            root.Add(template);
            var addTemplate = new Button(AssignTemplate) { text = "New template..." };
            root.Add(addTemplate);
            root.Add(new PropertyField(serializedObject.FindProperty("tags")));

            var edit = new Toggle("Edit slots in the Scene view") { value = EditSlots };
            edit.RegisterValueChangedCallback(e => EditSlots = e.newValue);
            root.Add(edit);

            var live = new Label();
            root.Add(live);

            void Update()
            {
                if (target == null) return;
                var o = (SmartObject)target;
                addWorld.style.display = o.world == null ? DisplayStyle.Flex : DisplayStyle.None;
                addTemplate.style.display = o.template == null ? DisplayStyle.Flex : DisplayStyle.None;
                edit.SetEnabled(o.template != null);
                live.text = Describe(o);
                live.style.display = live.text.Length == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            }
            root.schedule.Execute(Update).Every(200);
            Update();
            return root;
        }

        public static string Describe(SmartObject o)
        {
            if (!o.IsRegistered || o.world == null || !o.world.IsCreated || o.template == null || !Sobj.Handle.IsAttached) return "";
            var text = new StringBuilder("Live slots:");
            for (uint i = 0; i < o.template.slots.Count; i++)
            {
                if (!o.world.TryGetSlot(o.Handle, i, out var info)) continue;
                text.Append($"\n  {i}: {StateName(info.state)}");
                if (info.claimer != 0) text.Append($" by agent {info.claimer}");
                if (info.enabled == 0) text.Append(" (object disabled)");
            }
            return text.ToString();
        }

        public static string StateName(uint state) =>
            state == AgesSobjH.AGES_SOBJ_SLOT_FREE ? "free"
            : state == AgesSobjH.AGES_SOBJ_SLOT_CLAIMED ? "claimed"
            : state == AgesSobjH.AGES_SOBJ_SLOT_IN_USE ? "in use" : "?";

        void AssignWorld()
        {
            var world = FindAnyObjectByType<SmartObjectWorld>();
            if (world == null)
            {
                var go = new GameObject("Smart Object World");
                Undo.RegisterCreatedObjectUndo(go, "Create smart object world");
                world = Undo.AddComponent<SmartObjectWorld>(go);
            }
            serializedObject.FindProperty("world").objectReferenceValue = world;
            serializedObject.ApplyModifiedProperties();
        }

        void AssignTemplate()
        {
            var template = SmartObjectTemplateEditor.CreateAsset(target.name);
            if (template == null) return;
            serializedObject.Update();
            serializedObject.FindProperty("template").objectReferenceValue = template;
            serializedObject.ApplyModifiedProperties();
        }

        void OnSceneGUI()
        {
            var o = (SmartObject)target;
            if (!EditSlots || o.template == null) return;
            var t = o.transform;
            for (int i = 0; i < o.template.slots.Count; i++)
            {
                var slot = o.template.slots[i];
                Vector3 position = t.TransformPoint(slot.position);
                Quaternion rotation = t.rotation * Quaternion.Euler(slot.rotation);
                Handles.Label(position, $"slot {i}");

                EditorGUI.BeginChangeCheck();
                Vector3 moved = Handles.PositionHandle(position, Tools.pivotRotation == PivotRotation.Local ? rotation : Quaternion.identity);
                Quaternion turned = Handles.Disc(rotation, position, t.up, HandleUtility.GetHandleSize(position) * 0.8f, false, 0);
                if (EditorGUI.EndChangeCheck())
                {
                    Undo.RecordObject(o.template, "Edit smart object slot");
                    slot.position = t.InverseTransformPoint(moved);
                    slot.rotation = (Quaternion.Inverse(t.rotation) * turned).eulerAngles;
                    o.template.slots[i] = slot;
                    EditorUtility.SetDirty(o.template);
                }
                Handles.ArrowHandleCap(0, position, rotation, HandleUtility.GetHandleSize(position) * 0.7f, EventType.Repaint);
            }
        }

        [MenuItem("GameObject/AGES/Smart Objects/Smart Object", false, 10)]
        static void Create(MenuCommand command)
        {
            var go = new GameObject("Smart Object");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create smart object");
            var smart = Undo.AddComponent<SmartObject>(go);
            smart.world = FindAnyObjectByType<SmartObjectWorld>();
            if (smart.world == null) smart.world = Undo.AddComponent<SmartObjectWorld>(go);
            Selection.activeGameObject = go;
        }
    }
}
