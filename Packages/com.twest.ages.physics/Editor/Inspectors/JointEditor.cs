// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    [CustomEditor(typeof(AgesJoint))]
    [CanEditMultipleObjects]
    public sealed class AgesJointEditor : PhysicsInspector
    {
        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("preset"));
            body.Add(Field("connectedBody"));
            Section(body, "Anchors", true, "anchor", "axis", "secondaryAxis", "autoConnectedAnchor", "connectedAnchor");
            var custom = Section(body, "Motion", true, "xMotion", "yMotion", "zMotion", "twistMotion", "swing1Motion", "swing2Motion");
            var limits = Section(body, "Limits", true, "useLimits", "linearLimit", "twistLimit", "swing1Limit", "swing2Limit",
                                 "softLimits", "limitStiffness", "limitDamping", "limitBounce");
            var motor = Section(body, "Angular drive (motor)", false, "angularDrive", "targetRotation", "targetAngularVelocity",
                                "angularSpring", "angularDamper", "angularMaxTorque", "driveIsAcceleration");
            Section(body, "Linear drive", false, "linearDrive", "targetPosition", "targetVelocity", "linearSpring", "linearDamper",
                    "linearMaxForce");
            Section(body, "Breaking and collision", true, "breakForce", "breakTorque", "projection", "enableCollision");
            Section(body, "Events", false, "onBroken");

            PropertyField Of(VisualElement s, string path) => s.Query<PropertyField>().ToList().First(f => f.bindingPath == path);
            void Show(VisualElement e, bool on) => e.style.display = on ? DisplayStyle.Flex : DisplayStyle.None;
            void Refresh()
            {
                var preset = (AgesJointPreset)serializedObject.FindProperty("preset").enumValueIndex;
                bool many = serializedObject.FindProperty("preset").hasMultipleDifferentValues;
                Show(custom, many || preset == AgesJointPreset.Custom);
                Show(limits, many || preset != AgesJointPreset.Fixed && preset != AgesJointPreset.Ball);
                Show(Of(limits, "useLimits"), many || preset == AgesJointPreset.Hinge || preset == AgesJointPreset.Slider);
                Show(Of(limits, "linearLimit"), many || preset == AgesJointPreset.Slider || preset == AgesJointPreset.Custom);
                Show(Of(limits, "twistLimit"), many || preset != AgesJointPreset.Slider);
                Show(Of(limits, "swing1Limit"), many || preset == AgesJointPreset.ConeTwist || preset == AgesJointPreset.Custom);
                Show(Of(limits, "swing2Limit"), many || preset == AgesJointPreset.ConeTwist || preset == AgesJointPreset.Custom);
                bool angular = serializedObject.FindProperty("angularDrive").enumValueIndex != (int)AgesAngularDrive.None;
                foreach (var f in motor.Query<PropertyField>().ToList())
                    if (f.bindingPath != "angularDrive") Show(f, angular);
            }
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
            body.schedule.Execute(Refresh).StartingIn(1);

            var joint = (AgesJoint)target;
            if (targets.Length > 1) return;
            Readout(body, stats =>
            {
                if (joint == null) return;
                if (joint.World != null && joint.World.TryGetJointState(joint, out var state))
                {
                    bool broken = (state.flags & AgesPhysH.AGES_PHYS_JOINT_STATE_BROKEN) != 0;
                    stats.Set("State", broken ? "broken" : "holding", broken ? AgesStatus.Error : AgesStatus.Ok);
                    float dt = Time.fixedDeltaTime;
                    stats.Set("Force", $"{state.linear_impulse.ToUnity().magnitude / dt:F1} N");
                    stats.Set("Torque", $"{state.angular_impulse.ToUnity().magnitude / dt:F1} N·m");
                }
                else stats.Set("State", "built in Play mode", AgesStatus.Off);
            });
        }

        void OnSceneGUI()
        {
            var j = (AgesJoint)target;
            var so = serializedObject;
            so.Update();
            var world = j.transform.TransformPoint(j.anchor);
            EditorGUI.BeginChangeCheck();
            Handles.color = PhysicsStyles.Accent;
            var moved = Handles.PositionHandle(world, j.transform.rotation);
            if (EditorGUI.EndChangeCheck())
            {
                so.FindProperty("anchor").vector3Value = j.transform.InverseTransformPoint(moved);
                so.ApplyModifiedProperties();
            }
        }
    }
}
