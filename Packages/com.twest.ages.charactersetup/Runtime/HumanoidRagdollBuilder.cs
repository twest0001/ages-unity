// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>One simulated bone of a character's ragdoll.</summary>
    [Serializable]
    public sealed class RagdollBodyRef
    {
        public HumanBodyBones role;
        public Transform bone;
        public Rigidbody body;
        public ConfigurableJoint joint;
        public Collider collider;
        [Tooltip("The bone's local rotation when the ragdoll was built (the joint's zero).")] public Quaternion restLocalRotation = Quaternion.identity;
        [Tooltip("The bone's local position when the ragdoll was built.")] public Vector3 restLocalPosition;
    }

    /// <summary>What <see cref="HumanoidRagdollBuilder.Build"/> makes.</summary>
    [Serializable]
    public sealed class RagdollBuildOptions
    {
        [Min(1), Tooltip("Total mass of the ragdoll in kg.")] public float totalMass = 75f;
        [Tooltip("How loose the joints are.")] public RagdollStyle style = RagdollStyle.Realistic;
        [Min(0), Tooltip("Character height in meters. 0: measured from the bones.")] public float height;
        [Tooltip("Layer for the bone bodies. -1 keeps each bone's own layer.")] public int layer = -1;
    }

    /// <summary>
    /// Adds a ragdoll to a humanoid: a collider and Rigidbody on each major bone, joined by joints with human limits
    /// (hinge elbows and knees that cannot bend backwards, limited twist and swing elsewhere). Bodies start kinematic.
    /// Safe to run in the editor, so the result is saved with the scene or prefab.
    /// </summary>
    public static class HumanoidRagdollBuilder
    {
        /// <summary>Character height measured from the head and the feet along the root's up axis.</summary>
        public static float EstimateHeight(HumanoidBoneMap map, Transform root)
        {
            var head = map.Get(HumanBodyBones.Head);
            if (head == null) return 1.8f;
            float feet = root.position.y;
            Vector3 up = root.up;
            float low = Vector3.Dot(root.position, up);
            foreach (var f in new[] { HumanBodyBones.LeftFoot, HumanBodyBones.RightFoot })
            {
                var t = map.Get(f);
                if (t != null) low = Mathf.Min(low, Vector3.Dot(t.position, up) - 0.08f);
            }
            feet = low;
            return Mathf.Clamp((Vector3.Dot(head.position, up) - feet) * 1.12f, 0.3f, 10f);
        }

        /// <summary>True when the bones already carry a ragdoll body and joint.</summary>
        public static bool HasRagdoll(HumanoidBoneMap map)
        {
            int n = 0;
            foreach (var b in HumanoidBoneMap.Core)
            {
                var t = map.Get(b);
                if (t != null && t.GetComponent<Rigidbody>() != null && t.GetComponent<Collider>() != null) n++;
            }
            return n >= 10;
        }

        /// <summary>Removes the bodies, colliders and joints this builder made on the mapped bones.</summary>
        public static void Remove(HumanoidBoneMap map)
        {
            foreach (var b in HumanoidBoneMap.Core)
            {
                var t = map.Get(b);
                if (t == null) continue;
                foreach (var j in t.GetComponents<Joint>()) DestroyNow(j);
                foreach (var c in t.GetComponents<Collider>()) DestroyNow(c);
                foreach (var r in t.GetComponents<Rigidbody>()) DestroyNow(r);
            }
        }

        static void DestroyNow(UnityEngine.Object o)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }

        /// <summary>Builds the ragdoll and returns its bodies, parents first. Existing ragdoll parts on the bones are replaced.</summary>
        public static List<RagdollBodyRef> Build(HumanoidBoneMap map, Transform root, RagdollBuildOptions options = null)
        {
            options ??= new RagdollBuildOptions();
            Remove(map);
            float height = options.height > 0 ? options.height : EstimateHeight(map, root);
            float limitScale = RagdollRecipe.LimitScale(options.style);
            var present = new Dictionary<HumanBodyBones, RagdollBodyRef>();
            var result = new List<RagdollBodyRef>();

            float shareSum = 0;
            foreach (var part in RagdollRecipe.Parts) if (map.Has(part.bone)) shareSum += part.mass;
            if (shareSum <= 0) return result;

            foreach (var part in RagdollRecipe.Parts)
            {
                var bone = map.Get(part.bone);
                if (bone == null) continue;
                var parentRef = FindParent(part.bone, map, present);
                var end = FindEnd(part, map);

                var go = bone.gameObject;
                if (options.layer >= 0) go.layer = options.layer;
                var collider = AddCollider(part, bone, end, parentRef?.bone, root, height);

                var rb = go.AddComponent<Rigidbody>();
                rb.mass = Mathf.Max(0.05f, options.totalMass * part.mass / shareSum);
                rb.linearDamping = 0.05f;
                rb.angularDamping = 0.35f;
                rb.maxAngularVelocity = 20f;
                rb.solverIterations = 12;
                rb.solverVelocityIterations = 4;
                rb.collisionDetectionMode = CollisionDetectionMode.ContinuousSpeculative;
                rb.isKinematic = true;

                ConfigurableJoint joint = null;
                if (parentRef != null)
                {
                    joint = go.AddComponent<ConfigurableJoint>();
                    ConfigureJoint(joint, part, bone, end, parentRef.body, root, limitScale, options.style);
                }

                var entry = new RagdollBodyRef
                {
                    role = part.bone, bone = bone, body = rb, joint = joint, collider = collider,
                    restLocalRotation = bone.localRotation, restLocalPosition = bone.localPosition,
                };
                present[part.bone] = entry;
                result.Add(entry);
            }
            return result;
        }

        static RagdollBodyRef FindParent(HumanBodyBones bone, HumanoidBoneMap map, Dictionary<HumanBodyBones, RagdollBodyRef> present)
        {
            var current = bone;
            for (int guard = 0; guard < 8; guard++)
            {
                RagdollRecipe.Part? found = null;
                foreach (var p in RagdollRecipe.Parts) if (p.bone == current) { found = p; break; }
                if (found == null || found.Value.parent == HumanBodyBones.LastBone) return null;
                current = found.Value.parent;
                if (present.TryGetValue(current, out var r)) return r;
            }
            return null;
        }

        static Transform FindEnd(RagdollRecipe.Part part, HumanoidBoneMap map)
        {
            // The first present bone further along the chain, so a missing chest or neck does not leave a gap.
            switch (part.bone)
            {
                case HumanBodyBones.Hips: return First(map, HumanBodyBones.Spine, HumanBodyBones.Chest, HumanBodyBones.Neck, HumanBodyBones.Head);
                case HumanBodyBones.Spine: return First(map, HumanBodyBones.Chest, HumanBodyBones.Neck, HumanBodyBones.Head);
                case HumanBodyBones.Chest: return First(map, HumanBodyBones.Neck, HumanBodyBones.Head);
                case HumanBodyBones.Neck: return First(map, HumanBodyBones.Head);
            }
            var end = part.end == HumanBodyBones.LastBone ? null : map.Get(part.end);
            if (end != null) return end;
            // No foot or hand bone: a shin or forearm still ends at its own last child (often an "_end" tip).
            if (part.bone == HumanBodyBones.LeftLowerLeg || part.bone == HumanBodyBones.RightLowerLeg ||
                part.bone == HumanBodyBones.LeftLowerArm || part.bone == HumanBodyBones.RightLowerArm)
            {
                var bone = map.Get(part.bone);
                var t = bone;
                while (t != null && t.childCount > 0) t = t.GetChild(0);
                return t != bone ? t : null;
            }
            return null;
        }

        static Transform First(HumanoidBoneMap map, params HumanBodyBones[] bones)
        {
            foreach (var b in bones) { var t = map.Get(b); if (t != null) return t; }
            return null;
        }

        // ---- colliders -------------------------------------------------------------------------------------------

        static Collider AddCollider(RagdollRecipe.Part part, Transform bone, Transform end, Transform parent, Transform root, float height)
        {
            float r = part.radius * height;
            Vector3 up = root.up, right = root.right, fwd = root.forward;
            switch (part.shape)
            {
                case RagdollRecipe.Shape.Sphere:
                {
                    var c = bone.gameObject.AddComponent<SphereCollider>();
                    var worldCentre = bone.position + up * (r * 1.05f);
                    c.center = bone.InverseTransformPoint(worldCentre);
                    c.radius = r / MaxScale(bone);
                    return c;
                }
                case RagdollRecipe.Shape.Box:
                {
                    var c = bone.gameObject.AddComponent<BoxCollider>();
                    bool foot = part.bone == HumanBodyBones.LeftFoot || part.bone == HumanBodyBones.RightFoot;
                    Vector3 worldCentre;
                    float up2 = r * 2f, wide = 0.085f * height, length = 0.15f * height;
                    if (foot) worldCentre = bone.position + fwd * (length * 0.3f) - up * (r * 0.4f);
                    else worldCentre = bone.position;
                    c.center = bone.InverseTransformPoint(worldCentre);
                    c.size = LocalSize(bone, up2, wide, length, up, right, fwd);
                    return c;
                }
            }

            bool torso = part.bone == HumanBodyBones.Hips || part.bone == HumanBodyBones.Spine || part.bone == HumanBodyBones.Chest;
            if (torso)
            {
                float len = end != null ? Mathf.Max(0.05f * height, Vector3.Dot(end.position - bone.position, up)) : 0.12f * height;
                if (part.bone == HumanBodyBones.Hips) len = Mathf.Max(len, 0.1f * height);
                float width = (part.bone == HumanBodyBones.Chest ? 0.19f : 0.16f) * height;
                float depth = (part.bone == HumanBodyBones.Chest ? 0.11f : 0.09f) * height;
                Vector3 worldCentre = bone.position + up * (len * 0.5f);
                if (part.bone == HumanBodyBones.Hips) worldCentre = bone.position + up * (len * 0.25f);
                var c = bone.gameObject.AddComponent<BoxCollider>();
                c.center = bone.InverseTransformPoint(worldCentre);
                c.size = LocalSize(bone, len, width, depth, up, right, fwd);
                return c;
            }

            // Limb or neck: a capsule from the bone to the next one (hands continue the forearm).
            Vector3 a = bone.position, b;
            if (end != null) b = end.position;
            else
            {
                Vector3 dir = parent != null ? (bone.position - parent.position) : up;
                if (dir.sqrMagnitude < 1e-8f) dir = -up;
                b = a + dir.normalized * Mathf.Max(0.04f * height, (parent != null ? (bone.position - parent.position).magnitude : 0f) * 0.4f);
            }
            Vector3 d = b - a;
            float lenW = Mathf.Max(d.magnitude, 1e-4f);
            Vector3 localDir = bone.InverseTransformDirection(d / lenW);
            int axis = DominantAxis(localDir);
            var cap = bone.gameObject.AddComponent<CapsuleCollider>();
            cap.direction = axis;
            cap.center = bone.InverseTransformPoint((a + b) * 0.5f);
            float s = Mathf.Max(1e-4f, Mathf.Abs(bone.lossyScale[axis]));
            float other = OtherScale(bone, axis);
            cap.radius = r / other;
            cap.height = Mathf.Max(lenW / s, cap.radius * 2f * (other / s));
            if (cap.height < cap.radius * 2f) cap.height = cap.radius * 2f;
            return cap;
        }

        static float MaxScale(Transform t)
        {
            var s = t.lossyScale;
            return Mathf.Max(1e-4f, Mathf.Max(Mathf.Abs(s.x), Mathf.Max(Mathf.Abs(s.y), Mathf.Abs(s.z))));
        }

        static float OtherScale(Transform t, int axis)
        {
            var s = t.lossyScale;
            float m = 0;
            for (int i = 0; i < 3; i++) if (i != axis) m = Mathf.Max(m, Mathf.Abs(s[i]));
            return Mathf.Max(1e-4f, m);
        }

        static int DominantAxis(Vector3 v)
        {
            float x = Mathf.Abs(v.x), y = Mathf.Abs(v.y), z = Mathf.Abs(v.z);
            return x >= y && x >= z ? 0 : (y >= z ? 1 : 2);
        }

        /// <summary>The local box size (per local axis) of a box that is upLen tall, rightLen wide and fwdLen deep in the world.</summary>
        static Vector3 LocalSize(Transform bone, float upLen, float rightLen, float fwdLen, Vector3 up, Vector3 right, Vector3 fwd)
        {
            var size = Vector3.zero;
            for (int i = 0; i < 3; i++)
            {
                var axisWorld = bone.TransformDirection(i == 0 ? Vector3.right : i == 1 ? Vector3.up : Vector3.forward).normalized;
                float v = Mathf.Max(upLen * Mathf.Abs(Vector3.Dot(axisWorld, up)),
                          Mathf.Max(rightLen * Mathf.Abs(Vector3.Dot(axisWorld, right)), fwdLen * Mathf.Abs(Vector3.Dot(axisWorld, fwd))));
                size[i] = Mathf.Max(0.005f, v / Mathf.Max(1e-4f, Mathf.Abs(bone.lossyScale[i])));
            }
            return size;
        }

        // ---- joints ----------------------------------------------------------------------------------------------

        static float Clamp(float deg) => Mathf.Clamp(deg, -175f, 175f);

        static void ConfigureJoint(ConfigurableJoint j, RagdollRecipe.Part part, Transform bone, Transform end, Rigidbody parent,
                                   Transform root, float limitScale, RagdollStyle style)
        {
            j.connectedBody = parent;
            j.autoConfigureConnectedAnchor = true;
            j.xMotion = j.yMotion = j.zMotion = ConfigurableJointMotion.Locked;
            j.angularXMotion = ConfigurableJointMotion.Limited;
            j.angularYMotion = ConfigurableJointMotion.Limited;
            j.angularZMotion = ConfigurableJointMotion.Limited;
            j.enableCollision = false;
            j.enablePreprocessing = false;
            j.projectionMode = JointProjectionMode.PositionAndRotation;
            j.projectionDistance = 0.05f;
            j.projectionAngle = 10f;
            j.rotationDriveMode = RotationDriveMode.Slerp;
            j.slerpDrive = new JointDrive { positionSpring = 0f, positionDamper = 0f, maximumForce = float.MaxValue };

            // The bone direction in the bone's own space (toward the next bone, or away from the parent).
            Vector3 d;
            if (end != null) d = bone.InverseTransformPoint(end.position);
            else d = bone.InverseTransformPoint(bone.position + (bone.position - parent.transform.position));
            if (d.sqrMagnitude < 1e-10f) d = Vector3.up;
            d.Normalize();
            Vector3 dWorld = bone.TransformDirection(d).normalized;

            if (part.joint == RagdollRecipe.JointKind.Hinge)
            {
                // Bends toward the character's front (elbow) or back (knee).
                bool knee = part.bone == HumanBodyBones.LeftLowerLeg || part.bone == HumanBodyBones.RightLowerLeg;
                Vector3 toward = knee ? -root.forward : root.forward;
                // The joint's X angle runs against the right-hand rule about the axis, so the axis points the other way round.
                Vector3 hingeWorld = Vector3.Cross(toward, dWorld);
                if (hingeWorld.sqrMagnitude < 1e-6f) hingeWorld = root.right;
                j.axis = bone.InverseTransformDirection(hingeWorld.normalized);
                j.secondaryAxis = d;
                j.lowAngularXLimit = new SoftJointLimit { limit = Clamp(part.twistLow * limitScale) };
                j.highAngularXLimit = new SoftJointLimit { limit = Clamp(part.twistHigh * (style == RagdollStyle.Floppy ? 1.1f : style == RagdollStyle.Stiff ? 0.75f : 1f)) };
                j.angularYLimit = new SoftJointLimit { limit = Mathf.Clamp(part.swing1 * limitScale, 0f, 175f) };
                j.angularZLimit = new SoftJointLimit { limit = Mathf.Clamp(part.swing2 * limitScale, 0f, 175f) };
                return;
            }

            // Ball joint: X is the twist along the bone, Y a swing about a sideways axis, Z the other swing.
            Vector3 refWorld = Mathf.Abs(Vector3.Dot(dWorld, root.right)) > 0.9f ? root.forward : root.right;
            Vector3 refLocal = bone.InverseTransformDirection(refWorld);
            Vector3 secondary = (refLocal - Vector3.Dot(refLocal, d) * d).normalized;
            j.axis = d;
            j.secondaryAxis = secondary;
            j.lowAngularXLimit = new SoftJointLimit { limit = Clamp(part.twistLow * limitScale) };
            j.highAngularXLimit = new SoftJointLimit { limit = Clamp(part.twistHigh * limitScale) };
            j.angularYLimit = new SoftJointLimit { limit = Mathf.Clamp(part.swing1 * limitScale, 0f, 175f) };
            j.angularZLimit = new SoftJointLimit { limit = Mathf.Clamp(part.swing2 * limitScale, 0f, 175f) };
        }
    }
}
