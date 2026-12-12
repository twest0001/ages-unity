// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Cameras.Editor
{
    /// <summary>
    /// The set's fields plus an "Add node" row per rig (a [SerializeReference] list
    /// cannot create typed elements on its own), with cook and name checks below.
    /// </summary>
    [CustomEditor(typeof(AgesCameraSet))]
    public sealed class AgesCameraSetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);

            var set = (AgesCameraSet)target;
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var rigIndex = new IntegerField("Add node to rig #") { value = 0 };
            rigIndex.AddToClassList("ages-grow");
            row.Add(rigIndex);
            var add = new Button { text = "Add node" };
            add.clicked += () =>
            {
                var menu = new GenericMenu();
                foreach (var type in TypeCache.GetTypesDerivedFrom<CameraNodeData>())
                {
                    if (type.IsAbstract) continue;
                    var chosen = type;
                    menu.AddItem(new GUIContent(ObjectNames.NicifyVariableName(type.Name)), false,
                                 () => AddNode(set, rigIndex.value, chosen));
                }
                menu.ShowAsContext();
            };
            row.Add(add);
            body.Add(row);
        }

        void AddNode(AgesCameraSet set, int rig, Type type)
        {
            if (rig < 0 || rig >= set.rigs.Count) return;
            AgesUndo.Modify(set, "Add camera node", () => set.rigs[rig].nodes.Add((CameraNodeData)Activator.CreateInstance(type)));
            serializedObject.Update();
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var set = (AgesCameraSet)target;
            foreach (string message in CameraSetChecks.Check(set))
                yield return AgesIssue.Error(message, set);
        }
    }
}
