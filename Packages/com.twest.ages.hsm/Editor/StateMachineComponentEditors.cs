// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Hsm.EditorTools
{
    [CustomEditor(typeof(StateMachineRunner))]
    public sealed class StateMachineRunnerEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            root.Add(new PropertyField(serializedObject.FindProperty("host")));
            root.Add(new PropertyField(serializedObject.FindProperty("asset")));
            var setup = new Button(AssignHost) { text = "Use the scene's host (create one if there is none)" };
            root.Add(setup);

            var live = new VisualElement { style = { marginTop = 6 } };
            var path = new Label();
            live.Add(path);
            var values = new Foldout { text = "Parameters (live)", value = true };
            live.Add(values);
            var send = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            var eventName = new TextField { style = { flexGrow = 1 } };
            send.Add(eventName);
            send.Add(new Button(() => ((StateMachineRunner)target).SendEvent(eventName.value)) { text = "Send event" });
            live.Add(send);
            root.Add(live);

            var fields = new List<FloatField>();
            void Update()
            {
                if (target == null) return;
                var runner = (StateMachineRunner)target;
                setup.style.display = runner.host == null ? DisplayStyle.Flex : DisplayStyle.None;
                bool running = Application.isPlaying && runner.IsRunning && runner.asset != null && HsmSystem.Handle.IsAttached;
                live.style.display = running ? DisplayStyle.Flex : DisplayStyle.None;
                if (!running) return;
                path.text = runner.ActivePath;
                if (fields.Count != runner.asset.parameters.Count)
                {
                    values.Clear();
                    fields.Clear();
                    foreach (var p in runner.asset.parameters)
                    {
                        var field = new FloatField(p.name) { isDelayed = true };
                        string name = p.name;
                        field.RegisterValueChangedCallback(e => ((StateMachineRunner)target).SetParameter(name, e.newValue));
                        fields.Add(field);
                        values.Add(field);
                    }
                }
                for (int i = 0; i < fields.Count; i++)
                    if (fields[i].focusController?.focusedElement != fields[i] && TryRead(runner, i, out float value))
                        fields[i].SetValueWithoutNotify(value);
            }
            root.schedule.Execute(Update).Every(100);
            Update();
            return root;
        }

        static unsafe bool TryRead(StateMachineRunner runner, int index, out float value)
        {
            uint bits;
            var h = HsmSystem.Handle;
            bool ok = h.Api.params_read(h.Context, runner.Instance, (uint)index, 1, &bits) >= 0;
            value = !ok ? 0 : runner.asset.parameters[index].type == ParameterType.Int ? unchecked((int)bits) : *(float*)&bits;
            return ok;
        }

        void AssignHost()
        {
            var host = FindAnyObjectByType<StateMachineHost>();
            if (host == null)
            {
                var go = new GameObject("State Machine Host");
                Undo.RegisterCreatedObjectUndo(go, "Create state machine host");
                host = Undo.AddComponent<StateMachineHost>(go);
            }
            serializedObject.FindProperty("host").objectReferenceValue = host;
            serializedObject.ApplyModifiedProperties();
        }
    }

    [CustomEditor(typeof(StateMachineHost))]
    public sealed class StateMachineHostEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var live = new Label();
            root.Add(live);
            root.Add(new Button(() => HsmDebuggerWindow.Open()) { text = "Open State Machine Debugger" });
            void Update()
            {
                if (target == null) return;
                var host = (StateMachineHost)target;
                // Asking for the scheduler creates it, so only in Play Mode.
                live.text = Application.isPlaying
                    ? $"{host.Scheduler.Instances.Count} instances, {host.Scheduler.CommandsDispatched} commands, " +
                      $"tick runs as Burst: {host.Scheduler.RanAsBurst}"
                    : "Ticks the runners that point at it, in Play Mode.";
            }
            root.schedule.Execute(Update).Every(250);
            Update();
            return root;
        }

        [MenuItem("GameObject/AGES/State Machines/State Machine Host", false, 10)]
        static void Create(MenuCommand command)
        {
            var go = new GameObject("State Machine Host");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create state machine host");
            Undo.AddComponent<StateMachineHost>(go);
            Selection.activeGameObject = go;
        }
    }
}
