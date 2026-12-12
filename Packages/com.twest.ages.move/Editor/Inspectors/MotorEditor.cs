// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Move.EditorTools
{
    [CustomEditor(typeof(AgesCharacterMotor))]
    [CanEditMultipleObjects]
    sealed class MotorEditor : AgesInspector
    {
        StatsPanel _live;

        protected override void BuildBody(VisualElement body)
        {
            var setup = new AgesSection("Setup", "move-motor-setup");
            foreach (var f in new[] { "movementSet", "world", "visual", "startMode" }) setup.Add(Field(f));
            body.Add(setup);

            var behaviour = new AgesSection("Behaviour", "move-motor-behaviour");
            foreach (var f in new[] { "handleJump", "handleStance", "faceMoveDirection" }) behaviour.Add(Field(f));
            body.Add(behaviour);

            var advanced = new AgesSection("Advanced", "move-motor-advanced", false);
            foreach (var f in new[] { "useProjectGravity", "customGravity", "planar", "planeNormal", "useRootMotion", "rootMotionAnimator", "rootMotionScale" })
                advanced.Add(Field(f));
#if AGES_INPUT_SYSTEM
            foreach (var f in new[] { "moveAction", "jumpAction", "crouchAction", "inputSpace" }) advanced.Add(Field(f));
#endif
            body.Add(advanced);

            if (EditorApplication.isPlaying && targets.Length == 1)
            {
                var live = new AgesSection("Live", "move-motor-live");
                _live = new StatsPanel();
                live.Add(_live);
                var open = new Button(() => MotionDebuggerWindow.Open()) { text = "Open Motion Debugger" };
                live.Add(open);
                body.Add(live);
                body.schedule.Execute(Refresh).Every(100);
            }
        }

        void Refresh()
        {
            var m = target as AgesCharacterMotor;
            if (m == null || _live == null) return;
            _live.Set("Mode", m.IsRegistered ? m.Mode : "not in a world", m.IsRegistered ? AgesStatus.Ok : AgesStatus.Off);
            _live.Set("Speed", $"{m.Velocity.magnitude:F2} m/s");
            _live.Set("Grounded", m.IsGrounded ? "yes" : "no");
            _live.Set("Crouched", m.IsCrouched ? "yes" : "no");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => ValidateMotor((AgesCharacterMotor)target);

        public static IEnumerable<AgesIssue> ValidateMotor(AgesCharacterMotor motor)
        {
            if (motor.movementSet == null)
                yield return AgesIssue.Error("No movement set: the character will not move.", motor).At("movementSet")
                    .WithFix("Create one", () => ConvertCharacterController.AssignNewSet(motor, null));
            var capsule = motor.GetComponent<CapsuleCollider>();
            if (capsule != null)
            {
                if (capsule.direction != 1)
                    yield return AgesIssue.Error("The capsule must point along Y.", capsule).WithFix("Set Y axis", () =>
                    {
                        AgesUndo.Record(capsule, "Set Capsule Axis");
                        capsule.direction = 1;
                        AgesUndo.Changed(capsule);
                    });
                if (capsule.height < capsule.radius * 2f)
                    yield return AgesIssue.Error("Capsule height is smaller than twice its radius.", capsule)
                        .WithFix("Set height to twice the radius", () => AgesUndo.Modify(capsule, "Set capsule height", () => capsule.height = capsule.radius * 2f));
                if (capsule.isTrigger)
                    yield return AgesIssue.Warning("A trigger capsule is invisible to other physics objects.", capsule)
                        .WithFix("Turn off Is Trigger", () => AgesUndo.Modify(capsule, "Turn off trigger", () => capsule.isTrigger = false));
            }
            var s = motor.transform.lossyScale;
            if (!Mathf.Approximately(s.x, s.y) || !Mathf.Approximately(s.y, s.z))
                yield return AgesIssue.Warning("Non-uniform scale: the simulation capsule may not match the collider.", motor)
                .WithFix("Make the scale uniform", () =>
                {
                    Undo.RecordObject(motor.transform, "Make scale uniform");
                    float u = Mathf.Abs(motor.transform.localScale.y) > 1e-4f ? Mathf.Abs(motor.transform.localScale.y) : 1f;
                    motor.transform.localScale = new Vector3(u, u, u);
                });
            var body = motor.GetComponent<Rigidbody>();
            if (body != null && !body.isKinematic)
                yield return AgesIssue.Error("A non-kinematic Rigidbody fights the simulation.", body).WithFix("Make kinematic", () =>
                {
                    AgesUndo.Record(body, "Make Kinematic");
                    body.isKinematic = true;
                    AgesUndo.Changed(body);
                });
            var controller = motor.GetComponent<CharacterController>();
            if (controller != null && controller.enabled)
                yield return AgesIssue.Error("The CharacterController also moves this object.", controller).WithFix("Disable it", () =>
                {
                    AgesUndo.Record(controller, "Disable CharacterController");
                    controller.enabled = false;
                    AgesUndo.Changed(controller);
                });
            if (motor.visual != null && !motor.visual.IsChildOf(motor.transform))
                yield return AgesIssue.Warning("The visual should be a child of this object: drag it under this object in the Hierarchy.", motor).At("visual");
            if (motor.useRootMotion && motor.rootMotionAnimator == null)
                yield return AgesIssue.Error("Root motion needs an Animator: assign one, or turn Use Root Motion off.", motor).At("rootMotionAnimator")
                    .WithFix(motor.GetComponentInChildren<Animator>() != null ? "Use the Animator below" : "Turn off root motion", () => AgesUndo.Modify(motor, "Fix root motion", () =>
                    {
                        var found = motor.GetComponentInChildren<Animator>();
                        if (found != null) motor.rootMotionAnimator = found; else motor.useRootMotion = false;
                    }));
        }
    }
}
