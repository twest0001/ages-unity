// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.EditorTools;
using UnityEngine;

namespace Ages.Rigvm.EditorTools
{
    /// <summary>
    /// Drag the position controls of a running rig in the Scene view. Exact for
    /// unscaled rigs. Values live in the instance, not in the asset.
    /// </summary>
    [EditorTool("AGES Rig Controls", typeof(RigGraph))]
    sealed unsafe class RigControlTool : EditorTool
    {
        public override void OnToolGUI(EditorWindow window)
        {
            var rig = target as RigGraph;
            if (rig == null || !rig.IsRunning || rig.graph == null || rig.graph.hierarchy == null) return;
            var library = RigVmLibrary.Handle;
            library.Complete();
            var root = rig.transform;
            foreach (var e in rig.graph.hierarchy.elements)
            {
                if (e.kind != RigElementKind.Control || e.controlType != RigControlType.Position) continue;
                var item = new AgesRigvmItemRef { kind = AgesRigvmH.AGES_RIGVM_ELEMENT_CONTROL, name_id = AgesCore.NameId(e.name) };
                AgesTransform model;
                if (library.Api.get_transforms(library.Context, rig.Handle, AgesRigvmH.AGES_RIGVM_SPACE_MODEL, &item, 1, &model) < 0)
                    continue;
                var position = root.TransformPoint(new Vector3(model.pos.x, model.pos.y, model.pos.z));
                Handles.Label(position, e.name);
                EditorGUI.BeginChangeCheck();
                var moved = Handles.PositionHandle(position, root.rotation);
                if (!EditorGUI.EndChangeCheck()) continue;
                var value = new AgesRigvmValue { inst = rig.Handle, name_id = item.name_id };
                if (library.Api.get_controls(library.Context, &value, 1) < 0) continue;
                var rotation = new Quaternion(model.rot.x, model.rot.y, model.rot.z, model.rot.w);
                var delta = Quaternion.Inverse(root.rotation * rotation) * (moved - position);
                var words = (float*)value.value;
                words[0] += delta.x;
                words[1] += delta.y;
                words[2] += delta.z;
                library.Api.set_controls(library.Context, &value, 1);
            }
        }
    }
}
