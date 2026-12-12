// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Authoring classes, one per node type. Angles are degrees here and radians in the
// cooked node; the conversion is CameraNodeData.Rad and nowhere else. Offsets are
// x = right, y = up, z = forward; rotations x = yaw, y = pitch, z = roll.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cameras
{
    public enum OffsetSpace { Camera, Pivot, Control, World }
    public enum InterpType { None, CriticalDamper, Iir, DoubleIir, AccelDecel }
    public enum SafePosition { Pivot, Joint }
    public enum AutoRotateDirection { PivotForward, Velocity }

    [Serializable]
    public struct InterpSettings
    {
        [Tooltip("Smoothing method: none, critical damper, one or two IIR filters, or accelerate and decelerate.")]
        public InterpType type;
        [Tooltip("Natural frequency, speed or acceleration, by type")] public float a;
        [Tooltip("Intermediate speed or deceleration")] public float b;
        [Tooltip("Max speed")] public float c;
    }

    [Serializable]
    public struct VariableBinding
    {
        [Tooltip("Index into the node's parameter slots")] public int slot;
        [Tooltip("Name of the camera variable that drives the parameter in the chosen slot.")]
        public string variable;
    }

    [Serializable]
    public abstract unsafe class CameraNodeData
    {
        [Tooltip("Turn the node off without removing it.")]
        public bool enabled = true;
        [Tooltip("Camera variables that override this node's parameters while the rig runs.")]
        public List<VariableBinding> bindings = new List<VariableBinding>();

        public abstract int Type { get; }
        protected abstract void Fill(AgesCameraNode* n);

        public static float Rad(float degrees) => degrees * Mathf.Deg2Rad;
        protected static void Offset(float* p, int at, Vector3 v) { p[at] = v.x; p[at + 1] = v.y; p[at + 2] = v.z; }
        protected static void Rotation(float* p, int at, Vector3 deg) { p[at] = Rad(deg.x); p[at + 1] = Rad(deg.y); p[at + 2] = Rad(deg.z); }
        protected static void Interp(float* p, int at, InterpSettings s) { p[at] = s.a; p[at + 1] = s.b; p[at + 2] = s.c; }
        protected static uint Bit(bool on, uint bit) => on ? bit : 0u;

        public AgesCameraNode Cook()
        {
            AgesCameraNode n = default;
            n.type = Type;
            Fill(&n);
            int count = Math.Min(bindings.Count, 4);
            n.bind_count = (uint)count;
            for (int i = 0; i < count; i++)
            {
                n.bind_slot[i] = (uint)Math.Max(0, bindings[i].slot);
                n.bind_variable[i] = AgesCore.NameId(bindings[i].variable);
            }
            return n;
        }
    }

    [Serializable]
    public sealed unsafe class OffsetNode : CameraNodeData
    {
        [Tooltip("Space the offset and rotation are applied in.")]
        public OffsetSpace space;
        [Tooltip("meters: right, up, forward")] public Vector3 offset;
        [Tooltip("degrees: yaw, pitch, roll")] public Vector3 rotation;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_OFFSET;
        protected override void Fill(AgesCameraNode* n) { n->i[0] = (int)space; Offset(n->p, 0, offset); Rotation(n->p, 3, rotation); }
    }

    [Serializable]
    public sealed unsafe class SetLocationNode : CameraNodeData
    {
        [Tooltip("Space the location is given in.")]
        public OffsetSpace space = OffsetSpace.Pivot;
        [Tooltip("meters: right, up, forward")] public Vector3 location;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_SET_LOCATION;
        protected override void Fill(AgesCameraNode* n) { n->i[0] = (int)space; Offset(n->p, 0, location); }
    }

    [Serializable]
    public sealed unsafe class SetRotationNode : CameraNodeData
    {
        [Tooltip("Space the rotation is given in.")]
        public OffsetSpace space = OffsetSpace.Control;
        [Tooltip("degrees: yaw, pitch, roll")] public Vector3 rotation;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_SET_ROTATION;
        protected override void Fill(AgesCameraNode* n) { n->i[0] = (int)space; Rotation(n->p, 0, rotation); }
    }

    [Serializable]
    public sealed unsafe class AttachNode : CameraNodeData
    {
        [Tooltip("Follow the subject pivot's position.")]
        public bool location = true;
        [Tooltip("Follow the subject pivot's rotation.")]
        public bool rotation;
        [Tooltip("meters, pivot space")] public Vector3 offset;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_ATTACH;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(location, AgesCameraH.AGES_CAMERA_ATTACH_LOCATION) | Bit(rotation, AgesCameraH.AGES_CAMERA_ATTACH_ROTATION);
            Offset(n->p, 0, offset);
        }
    }

    [Serializable]
    public sealed unsafe class BoomArmNode : CameraNodeData
    {
        [Tooltip("meters: right, up, forward (negative = behind)")] public Vector3 offset = new Vector3(0.5f, 0.3f, -3.5f);
        [Min(0)] public float maxForwardFactor;
        [Min(0)] public float maxBackwardFactor;
        [Tooltip("Smoothing applied to the arm length as it extends and retracts.")]
        public InterpSettings interpolation;
        [Tooltip("Add the control rotation to the camera rotation")] public bool additiveRotation;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_BOOM_ARM;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(additiveRotation, AgesCameraH.AGES_CAMERA_BOOM_ADDITIVE_ROTATION);
            Offset(n->p, 0, offset);
            n->p[3] = maxForwardFactor; n->p[4] = maxBackwardFactor;
            Interp(n->p, 5, interpolation);
            n->i[0] = (int)interpolation.type;
        }
    }

    [Serializable]
    public sealed unsafe class InputRotateNode : CameraNodeData
    {
        [Tooltip("degrees per second at full input")] public float yawSpeed = 180f;
        [Tooltip("degrees per second at full input")] public float pitchSpeed = 120f;
        [Tooltip("degrees, positive looks up")] public Vector2 pitchLimits = new Vector2(-70f, 70f);
        [Tooltip("degrees; equal values = unlimited")] public Vector2 yawLimits;
        [Tooltip("Empty = ages.look_input")] public string variable;
        [Tooltip("Flip the look direction for yaw or pitch, for example for inverted vertical look.")]
        public bool invertYaw, invertPitch;
        [Tooltip("The variable is an angle in radians this frame, not a rate")] public bool absolute;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_INPUT_ROTATE;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(invertYaw, AgesCameraH.AGES_CAMERA_INPUT_INVERT_YAW) | Bit(invertPitch, AgesCameraH.AGES_CAMERA_INPUT_INVERT_PITCH)
                     | Bit(absolute, AgesCameraH.AGES_CAMERA_INPUT_ABSOLUTE);
            n->p[0] = Rad(yawSpeed); n->p[1] = Rad(pitchSpeed);
            n->p[2] = Rad(pitchLimits.x); n->p[3] = Rad(pitchLimits.y);
            n->p[4] = Rad(yawLimits.x); n->p[5] = Rad(yawLimits.y);
            n->i[0] = string.IsNullOrEmpty(variable) ? 0 : unchecked((int)AgesCore.NameId(variable));
        }
    }

    [Serializable]
    public sealed unsafe class AutoRotateNode : CameraNodeData
    {
        [Tooltip("seconds without look input before rotating")] public float wait = 1f;
        [Tooltip("degrees")] public float deactivationThreshold = 1f;
        public InterpSettings interpolation = new InterpSettings { type = InterpType.Iir, a = 4f };
        [Tooltip("Direction to rotate toward: the pivot's forward or its velocity.")]
        public AutoRotateDirection direction;
        [Tooltip("Which axes auto rotation turns: yaw (left and right) and pitch (up and down).")]
        public bool yaw = true, pitch;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_AUTO_ROTATE;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(yaw, 1u) | Bit(pitch, 2u);
            n->p[0] = wait; n->p[1] = Rad(deactivationThreshold);
            Interp(n->p, 2, interpolation);
            n->i[0] = (int)interpolation.type; n->i[1] = (int)direction;
        }
    }

    [Serializable]
    public sealed unsafe class DampenPositionNode : CameraNodeData
    {
        [Tooltip("Space the damping is applied in.")]
        public OffsetSpace space = OffsetSpace.Pivot;
        [Tooltip("0 = off")] public float forward = 8f, lateral = 8f, vertical = 6f;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_DAMPEN_POSITION;
        protected override void Fill(AgesCameraNode* n) { n->i[0] = (int)space; n->p[0] = forward; n->p[1] = lateral; n->p[2] = vertical; }
    }

    [Serializable]
    public sealed unsafe class DampenRotationNode : CameraNodeData
    {
        [Tooltip("0 = off")] public float yaw = 10f, pitch = 10f, roll = 10f;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_DAMPEN_ROTATION;
        protected override void Fill(AgesCameraNode* n) { n->p[0] = yaw; n->p[1] = pitch; n->p[2] = roll; }
    }

    [Serializable]
    public sealed unsafe class LensNode : CameraNodeData
    {
        [Tooltip("Apply the field of view below; when off, the camera keeps its current value.")]
        public bool setFieldOfView = true;
        [Tooltip("degrees, on the set's FOV axis")] public float fieldOfView = 60f;
        [Tooltip("Apply the focal length below; when off, the camera keeps its current value.")]
        public bool setFocalLength;
        [Tooltip("mm; enables the physical camera")] public float focalLength = 35f;
        [Tooltip("Apply the aperture below; when off, the camera keeps its current value.")] public bool setAperture; [Tooltip("f-stop")] public float aperture = 2.8f;
        [Tooltip("Apply the focus distance below; when off, the camera keeps its current value.")] public bool setFocusDistance; [Tooltip("metres")] public float focusDistance = 5f;
        [Tooltip("Apply the sensor size below; when off, the camera keeps its current value.")] public bool setSensor; [Tooltip("mm")] public Vector2 sensorSize = new Vector2(36f, 24f);
        [Tooltip("Apply the clip planes below; when off, the camera keeps its current values.")] public bool setClipPlanes; [Tooltip("meters: near, far")] public Vector2 clipPlanes = new Vector2(0.1f, 1000f);
        [Tooltip("Apply the orthographic width below; when off, the camera keeps its current projection.")] public bool setOrthographic; [Tooltip("metres")] public float orthographicWidth = 10f;
        [Tooltip("Apply the shutter speed and ISO below; when off, the camera keeps its current values.")] public bool setExposure; [Tooltip("1/s")] public float shutterSpeed = 60f; [Tooltip("Sensor sensitivity; higher is brighter and noisier.")] public float iso = 100f;
        [Tooltip("Apply the overscan value; when off, the camera keeps its current value.")]
        public bool setOverscan; [Tooltip("Extra image area rendered around the frame; 0 adds none.")] public float overscan;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_LENS;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(setFieldOfView, AgesCameraH.AGES_CAMERA_LENS_FOV) | Bit(setFocalLength, AgesCameraH.AGES_CAMERA_LENS_FOCAL)
                     | Bit(setAperture, AgesCameraH.AGES_CAMERA_LENS_APERTURE) | Bit(setFocusDistance, AgesCameraH.AGES_CAMERA_LENS_FOCUS)
                     | Bit(setSensor, AgesCameraH.AGES_CAMERA_LENS_SENSOR) | Bit(setClipPlanes, AgesCameraH.AGES_CAMERA_LENS_CLIP)
                     | Bit(setOrthographic, AgesCameraH.AGES_CAMERA_LENS_ORTHO) | Bit(setExposure, AgesCameraH.AGES_CAMERA_LENS_EXPOSURE)
                     | Bit(setOverscan, AgesCameraH.AGES_CAMERA_LENS_OVERSCAN);
            float* p = n->p;
            p[0] = Rad(fieldOfView); p[1] = focalLength; p[2] = aperture; p[3] = focusDistance;
            p[4] = sensorSize.x; p[5] = sensorSize.y; p[6] = clipPlanes.x; p[7] = clipPlanes.y;
            p[8] = orthographicWidth; p[9] = shutterSpeed; p[10] = iso; p[11] = overscan;
        }
    }

    [Serializable]
    public sealed unsafe class CollisionPushNode : CameraNodeData
    {
        [Tooltip("metres")] public float radius = 0.15f;
        [Tooltip("Layers the camera collision probe can hit.")]
        public LayerMask mask = Physics.DefaultRaycastLayers;
        [Tooltip("Where the collision probe starts: the pivot or the arm joint.")]
        public SafePosition safePosition;
        [Tooltip("Space the safe offset is given in.")]
        public OffsetSpace safeOffsetSpace = OffsetSpace.Pivot;
        [Tooltip("meters: right, up, forward")] public Vector3 safeOffset;
        [Tooltip("Smoothing used when the camera is pushed toward the subject by an obstacle.")]
        public InterpSettings push;
        public InterpSettings pull = new InterpSettings { type = InterpType.Iir, a = 6f };
        [Tooltip("Global layer rigs only")] public bool sameFrame;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_COLLISION_PUSH;
        protected override void Fill(AgesCameraNode* n)
        {
            n->query_mask = unchecked((uint)mask.value);
            n->flags = Bit(sameFrame, AgesCameraH.AGES_CAMERA_COLLISION_SAME_FRAME);
            n->p[0] = radius; Offset(n->p, 1, safeOffset);
            Interp(n->p, 4, push); Interp(n->p, 7, pull);
            n->i[0] = (int)safePosition; n->i[1] = (int)safeOffsetSpace; n->i[2] = (int)push.type; n->i[3] = (int)pull.type;
        }
    }

    [Serializable]
    public abstract unsafe class FramingNode : CameraNodeData
    {
        [Tooltip("-0.5..0.5, x right, y up")] public Vector2 idealPosition;
        [Tooltip("screen fractions: left, top, right, bottom")] public Vector4 deadZone = new Vector4(0.4f, 0.4f, 0.4f, 0.4f);
        [Tooltip("screen fractions: left, top, right, bottom")] public Vector4 softZone = new Vector4(0.2f, 0.2f, 0.2f, 0.2f);
        [Tooltip("Reframing speeds: the first when the subject leaves the dead zone, the second for slow recentering; higher is faster.")]
        public float reframeDamping = 5f, lowReframeDamping = 1f;
        [Tooltip("seconds")] public float reengageTime = 0.5f, disengageTime = 0.5f, anticipationTime;
        [Tooltip("Frame along the lateral and vertical axes, and start with the subject at its ideal position.")]
        public bool lateral = true, vertical = true, startAtIdeal = true;
        protected override void Fill(AgesCameraNode* n)
        {
            n->flags = Bit(lateral, AgesCameraH.AGES_CAMERA_FRAMING_LATERAL) | Bit(vertical, AgesCameraH.AGES_CAMERA_FRAMING_VERTICAL)
                     | Bit(startAtIdeal, AgesCameraH.AGES_CAMERA_FRAMING_INIT_IDEAL);
            float* p = n->p;
            p[0] = idealPosition.x; p[1] = idealPosition.y;
            for (int i = 0; i < 4; i++) { p[2 + i] = deadZone[i]; p[6 + i] = softZone[i]; }
            p[10] = reframeDamping; p[11] = lowReframeDamping; p[12] = reengageTime; p[13] = disengageTime; p[14] = anticipationTime;
        }
    }

    [Serializable] public sealed class FramingDollyNode : FramingNode { public override int Type => AgesCameraH.AGES_CAMERA_NODE_FRAMING_DOLLY; }
    [Serializable] public sealed class FramingPanningNode : FramingNode { public override int Type => AgesCameraH.AGES_CAMERA_NODE_FRAMING_PANNING; }

    [Serializable]
    public sealed unsafe class ShakeNode : CameraNodeData
    {
        [Tooltip("Name of the shake to play from the camera set.")]
        public string shake;
        [Tooltip("Multiplier on the shake strength; 1 is unchanged.")]
        public float scale = 1f;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_SHAKE;
        protected override void Fill(AgesCameraNode* n) { n->i[0] = unchecked((int)AgesCore.NameId(shake)); n->p[0] = scale; }
    }

    [Serializable]
    public sealed unsafe class AutoFocusNode : CameraNodeData
    {
        [Tooltip("0 = immediate")] public float damping = 8f;
        public override int Type => AgesCameraH.AGES_CAMERA_NODE_AUTO_FOCUS;
        protected override void Fill(AgesCameraNode* n) { n->p[0] = damping; }
    }
}
