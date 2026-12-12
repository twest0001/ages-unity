// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Bone, goal, chain and pose name fields: type the name or pick it from the rig.</summary>
    [CustomPropertyDrawer(typeof(AgesNameAttribute), true)]
    public sealed class AgesNameDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var row = new VisualElement();
            row.style.flexDirection = FlexDirection.Row;
            var field = new TextField(property.displayName) { tooltip = property.tooltip, isDelayed = true };
            field.BindProperty(property);
            field.AddToClassList("unity-base-field__aligned");
            field.style.flexGrow = 1;
            field.style.flexShrink = 1;
            row.Add(field);

            var captured = property.Copy();
            Button pick = null;
            pick = new Button(() =>
            {
                var entries = new List<AgesDropdown.Entry> { new AgesDropdown.Entry { Path = "(none)", Payload = "" } };
                entries.AddRange(Names(captured).Select(n => new AgesDropdown.Entry
                {
                    Path = n, Payload = n, Checked = n == captured.stringValue,
                }));
                AgesDropdown.Show(pick, property.displayName, entries, picked =>
                {
                    captured.serializedObject.Update();
                    captured.stringValue = (string)picked;
                    captured.serializedObject.ApplyModifiedProperties();
                });
            }) { text = "▾", tooltip = "Pick from the rig" };
            pick.AddToClassList("ages-icon-button");
            row.Add(pick);
            return row;
        }

        IEnumerable<string> Names(SerializedProperty property)
        {
            var target = property.serializedObject.targetObject;
            var name = (AgesNameAttribute)attribute;
            var side = name.side == AgesSide.CopyFrom ? CopyFromSide(property) : name.side;
            AgesRig rig = null;
            switch (target)
            {
                case AgesRig r: rig = r; break;
                case AgesRetargeter t:
                    if (name is AgesPoseAttribute)
                        return (side == AgesSide.Source ? t.sourcePoses : t.targetPoses).Select(p => p.name);
                    rig = side == AgesSide.Source ? t.sourceRig : t.targetRig;
                    break;
                case AgesIK ik: rig = ik.rig; break;
            }
            if (rig == null) return Enumerable.Empty<string>();
            switch (name)
            {
                case AgesGoalAttribute _: return rig.goals.Select(g => g.name);
                case AgesChainAttribute _: return rig.chains.Select(c => c.name);
                case AgesBoneAttribute _ when rig.skeleton != null: return rig.skeleton.boneNames.Skip(1);
                default: return Enumerable.Empty<string>();
            }
        }

        /// <summary>The skeleton a pin op's pairs copy from: the op's setting, three levels up.</summary>
        static AgesSide CopyFromSide(SerializedProperty property)
        {
            int at = property.propertyPath.LastIndexOf(".pairs.Array", System.StringComparison.Ordinal);
            var setting = at < 0 ? null : property.serializedObject.FindProperty(property.propertyPath.Substring(0, at) + ".copyFromSkeleton");
            return setting != null && setting.intValue == (int)AgesSkeletonSide.Source ? AgesSide.Source : AgesSide.Target;
        }

        public override void OnGUI(Rect position, SerializedProperty property, GUIContent label) =>
            EditorGUI.PropertyField(position, property, label);
    }
}
