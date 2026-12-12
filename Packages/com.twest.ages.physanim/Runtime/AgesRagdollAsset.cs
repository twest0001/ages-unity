// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Ages.Physics;
using UnityEngine;

namespace Ages.PhysAnim
{
    public enum RagdollShapeKind { Sphere, Box, Capsule }

    [Serializable]
    public sealed class RagdollShape
    {
        [Tooltip("Shape of the collider: sphere, box, or capsule.")]
        public RagdollShapeKind kind = RagdollShapeKind.Capsule;
        [Tooltip("Center in the bone's space.")] public Vector3 center;
        [Tooltip("Rotation of the shape in the bone's space, as Euler angles in degrees.")]
        public Vector3 rotation;
        [Min(0.001f)] public float radius = 0.05f;
        [Tooltip("Box: half size along each axis, in meters.")]
        public Vector3 halfExtents = new Vector3(0.05f, 0.05f, 0.05f);
        [Tooltip("Capsule: half the distance between the sphere centers, along the shape's Y.")]
        [Min(0)] public float halfHeight = 0.1f;
    }

    [Serializable]
    public sealed class RagdollBody
    {
        [Tooltip("Name of the bone this body is attached to.")]
        public string bone;
        [Tooltip("Follows the animation until something makes it simulate.")] public bool kinematic;
        [Min(0), Tooltip("kg. 0: from the shapes' volume.")] public float mass = 1f;
        [Range(0, 1)] public float blendWeight = 1f;
        [Tooltip("Multiplier of gravity on this body; 0 removes it and 1 is normal gravity.")]
        public float gravityMultiplier = 1f;
        [Min(0)] public float linearDamping = 0.01f;
        [Min(0)] public float angularDamping;
        [Tooltip("Whether this body collides with other bodies.")]
        public bool collides = true;
        [Tooltip("Collision shapes that make up the body.")]
        public List<RagdollShape> shapes = new List<RagdollShape>();
        [Tooltip("Names of the sets this body belongs to; controls and profiles can target a set.")]
        public List<string> sets = new List<string>();
    }

    /// <summary>A limit joint between a bone's body and an ancestor's.</summary>
    [Serializable]
    public sealed class RagdollJoint
    {
        [Tooltip("Name of the bone this joint is on.")]
        public string bone;
        [Tooltip("Name of the ancestor bone whose body this joint connects to.")]
        public string parentBone;
        [Tooltip("In the bone's space.")] public Vector3 twistAxis = Vector3.up;
        [Tooltip("In the bone's space, across the twist axis.")] public Vector3 swingAxis = Vector3.right;
        [Range(0, 180)] public float twist = 20f;
        [Range(0, 180)] public float swing1 = 45f;
        [Range(0, 180)] public float swing2 = 45f;
        [Tooltip("Limits give a little under load.")] public bool softLimits = true;
        [Min(0), Tooltip("1/s², soft limits.")] public float softStiffness = 5e6f;
        [Min(0), Tooltip("1/s, soft limits.")] public float softDamping = 5e3f;
        [Tooltip("Pull the bodies back together when the solver leaves a gap.")] public bool projection = true;
    }

    [Serializable]
    public sealed class RagdollControl
    {
        [Tooltip("Name of the control, used by profiles to target it.")]
        public string name;
        [Tooltip("Name of the bone the control drives.")]
        public string bone;
        [Tooltip("Empty: a world-space control.")] public string parentBone;
        [Tooltip("Turn the control off to skip it without deleting it.")]
        public bool enabled = true;
        [Tooltip("Targets follow the animation.")] public bool useAnimation = true;
        [Tooltip("Stop the controlled body from colliding with other bodies.")]
        public bool disableCollision;
        [Min(0), Tooltip("Hz.")] public float angularStrength = 6f;
        [Min(0)] public float angularDamping = 1f;
        [Min(0), Tooltip("Hz.")] public float linearStrength;
        [Min(0)] public float linearDamping = 1f;
        [Min(0), Tooltip("0 = unlimited.")] public float maxTorque;
        [Min(0), Tooltip("0 = unlimited.")] public float maxForce;
        [Tooltip("Names of the sets this control belongs to; profiles can target a set.")]
        public List<string> sets = new List<string>();
    }

    [Serializable]
    public sealed class RagdollProfileEntry
    {
        [Tooltip("A control or control set name; empty: every control.")] public string target;
        [Tooltip("Whether the target above is a set name instead of a control name.")]
        public bool targetIsSet;
        [Min(0)] public float angularStrength = 6f;
        [Min(0)] public float angularDamping = 1f;
        [Min(0)] public float linearStrength;
        [Min(0)] public float maxTorque;
    }

    [Serializable]
    public sealed class RagdollProfile
    {
        [Tooltip("Name of the profile, used to switch to it.")]
        public string name;
        [Tooltip("Per-control overrides that the profile applies.")]
        public List<RagdollProfileEntry> entries = new List<RagdollProfileEntry>();
    }

    [Serializable]
    public struct RagdollBonePair
    {
        [Tooltip("Name of the first bone of the pair.")]
        public string a;
        [Tooltip("Name of the second bone of the pair.")]
        public string b;
    }

    /// <summary>Bodies, joints, controls and profiles of one character's ragdoll.</summary>
    [CreateAssetMenu(menuName = "AGES/Physics Animation/Ragdoll", fileName = "Ragdoll")]
    [Icon("Packages/com.twest.ages.physanim/Editor/Icons/Ragdoll.png")]
    public sealed unsafe class AgesRagdollAsset : AgesCookedAsset
    {
        public AgesSkeleton skeleton;
        public List<RagdollBody> bodies = new List<RagdollBody>();
        public List<RagdollJoint> joints = new List<RagdollJoint>();
        public List<RagdollControl> controls = new List<RagdollControl>();
        public List<RagdollProfile> profiles = new List<RagdollProfile>();
        [Tooltip("Bodies that never collide with each other.")] public List<RagdollBonePair> disabledPairs = new List<RagdollBonePair>();

        public override void CollectDependencies(List<AgesCookedAsset> into) { }

        /// <summary>Reference pose of every bone relative to the skeleton's root.</summary>
        public AgesTransform[] ReferencePose()
        {
            var model = new Matrix4x4[skeleton.BoneCount];
            var rotation = new Quaternion[skeleton.BoneCount];
            var result = new AgesTransform[skeleton.BoneCount];
            for (int i = 0; i < result.Length; i++)
            {
                var rest = skeleton.restPose[i];
                int p = skeleton.parents[i];
                // Bone 0 is the object the skeleton is bound to: it is the model space.
                var local = i == 0 ? Matrix4x4.identity : Matrix4x4.TRS(rest.position, rest.rotation, rest.scale);
                var q = i == 0 ? Quaternion.identity : rest.rotation;
                model[i] = p >= 0 ? model[p] * local : local;
                rotation[i] = p >= 0 ? rotation[p] * q : q;
                result[i] = PhysAnimConvert.Native(model[i].GetColumn(3), rotation[i]);
            }
            return result;
        }

        /// <summary>Bone indices of the bodies, ascending, with each body's authoring entry. Throws on bad input.</summary>
        public List<(int bone, RagdollBody body)> SortedBodies()
        {
            if (skeleton == null) throw new InvalidOperationException("Assign a skeleton.");
            var sorted = new List<(int bone, RagdollBody body)>();
            foreach (var body in bodies)
            {
                int bone = skeleton.FindBone(body.bone);
                if (bone < 0) throw new InvalidOperationException($"The skeleton has no bone '{body.bone}'.");
                if (body.shapes.Count == 0) throw new InvalidOperationException($"Body '{body.bone}' has no shape.");
                sorted.Add((bone, body));
            }
            sorted.Sort((x, y) => x.bone.CompareTo(y.bone));
            for (int i = 1; i < sorted.Count; i++)
                if (sorted[i].bone == sorted[i - 1].bone)
                    throw new InvalidOperationException($"Two bodies on bone '{sorted[i].body.bone}'.");
            return sorted;
        }

        /// <summary>Cooks the blob through the library. Errors are stored in CookError.</summary>
        public void Cook(string idSource, string inputHash = null)
        {
            try
            {
                SetCooked(CookBlob(), IdFromString(idSource), inputHash);
            }
            catch (Exception e) when (e is InvalidOperationException || e is AgesException)
            {
                SetCookError(e.Message);
            }
        }

        static ulong SetMask(List<string> sets, List<uint> names)
        {
            ulong mask = 0;
            foreach (var set in sets)
            {
                uint id = AgesCore.NameId(set);
                int at = names.IndexOf(id);
                if (at < 0)
                {
                    if (names.Count == (int)AgesPhysanimH.AGES_PHYSANIM_MAX_SETS)
                        throw new InvalidOperationException("Too many sets.");
                    at = names.Count;
                    names.Add(id);
                }
                mask |= 1UL << at;
            }
            return mask;
        }

        byte[] CookBlob()
        {
            var sorted = SortedBodies();
            var reference = ReferencePose();
            var bodyOfBone = new Dictionary<string, int>();
            var bodyDefs = new List<AgesPhysanimBodyDef>();
            var shapeDefs = new List<AgesPhysanimShapeDef>();
            var bodySets = new List<uint>();
            foreach (var (bone, body) in sorted)
            {
                bodyOfBone[body.bone] = bodyDefs.Count;
                bodyDefs.Add(new AgesPhysanimBodyDef
                {
                    bone = bone,
                    movement = body.kinematic ? AgesPhysanimH.AGES_PHYSANIM_MOVEMENT_KINEMATIC
                                              : AgesPhysanimH.AGES_PHYSANIM_MOVEMENT_SIMULATED,
                    first_shape = (uint)shapeDefs.Count,
                    shape_count = (uint)body.shapes.Count,
                    mass = body.mass,
                    physics_blend_weight = body.blendWeight,
                    gravity_multiplier = body.gravityMultiplier,
                    flags = body.collides ? 0u : AgesPhysanimH.AGES_PHYSANIM_BODY_NO_COLLISION,
                    linear_damping = body.linearDamping,
                    angular_damping = body.angularDamping,
                    set_mask = SetMask(body.sets, bodySets),
                });
                foreach (var shape in body.shapes) shapeDefs.Add(Shape(shape));
            }

            int Body(string bone) => bodyOfBone.TryGetValue(bone ?? "", out int i)
                ? i : throw new InvalidOperationException($"No body on bone '{bone}'.");

            var jointDefs = new List<AgesPhysanimJointDef>();
            foreach (var joint in joints)
            {
                int child = Body(joint.bone), parent = Body(joint.parentBone);
                jointDefs.Add(Joint(joint, child, parent, reference[sorted[child].bone], reference[sorted[parent].bone]));
            }

            var controlSets = new List<uint>();
            var controlDefs = new List<AgesPhysanimControlDef>();
            foreach (var control in controls)
            {
                var data = new AgesPhysanimControlData
                {
                    flags = (control.enabled ? AgesPhysanimH.AGES_PHYSANIM_CONTROL_ENABLED : 0u)
                          | (control.useAnimation ? AgesPhysanimH.AGES_PHYSANIM_CONTROL_USE_ANIMATION : 0u)
                          | (control.disableCollision ? AgesPhysanimH.AGES_PHYSANIM_CONTROL_DISABLE_COLLISION : 0u)
                          | AgesPhysanimH.AGES_PHYSANIM_CONTROL_ACCELERATION,
                    angular_strength = control.angularStrength,
                    angular_damping_ratio = control.angularDamping,
                    linear_strength = control.linearStrength,
                    linear_damping_ratio = control.linearDamping,
                    max_torque = control.maxTorque,
                    max_force = control.maxForce,
                    linear_target_velocity_multiplier = 1f,
                    angular_target_velocity_multiplier = 1f,
                };
                controlDefs.Add(new AgesPhysanimControlDef
                {
                    name_id = AgesCore.NameId(control.name),
                    parent_body = string.IsNullOrEmpty(control.parentBone) ? -1 : Body(control.parentBone),
                    child_body = Body(control.bone),
                    set_mask = SetMask(control.sets, controlSets),
                    data = data,
                });
            }

            var updates = new List<AgesPhysanimControlUpdate>();
            var profileDefs = new List<AgesPhysanimProfileDef>();
            foreach (var profile in profiles)
            {
                var def = new AgesPhysanimProfileDef { name_id = AgesCore.NameId(profile.name), first_control_update = (uint)updates.Count };
                foreach (var entry in profile.entries) updates.Add(Update(entry));
                def.control_update_count = (uint)updates.Count - def.first_control_update;
                profileDefs.Add(def);
            }

            var pairs = new List<uint>();
            foreach (var pair in disabledPairs)
            {
                pairs.Add((uint)Body(pair.a));
                pairs.Add((uint)Body(pair.b));
            }

            var parents = (int[])skeleton.parents.Clone();
            var names = new uint[skeleton.BoneCount];
            for (int i = 0; i < names.Length; i++) names[i] = AgesCore.NameId(skeleton.boneNames[i]);

            var bodyArray = bodyDefs.ToArray();
            var shapeArray = shapeDefs.ToArray();
            var jointArray = jointDefs.ToArray();
            var controlArray = controlDefs.ToArray();
            var controlSetArray = controlSets.ToArray();
            var bodySetArray = bodySets.ToArray();
            var profileArray = profileDefs.ToArray();
            var updateArray = updates.ToArray();
            var pairArray = pairs.ToArray();

            PhysAnimSystem.Open();
            fixed (int* pParents = parents)
            fixed (AgesTransform* pRef = reference)
            fixed (uint* pNames = names)
            fixed (AgesPhysanimBodyDef* pBodies = bodyArray)
            fixed (AgesPhysanimShapeDef* pShapes = shapeArray)
            fixed (AgesPhysanimJointDef* pJoints = jointArray)
            fixed (AgesPhysanimControlDef* pControls = controlArray)
            fixed (uint* pControlSets = controlSetArray)
            fixed (uint* pBodySets = bodySetArray)
            fixed (AgesPhysanimProfileDef* pProfiles = profileArray)
            fixed (AgesPhysanimControlUpdate* pUpdates = updateArray)
            fixed (uint* pPairs = pairArray)
            {
                var desc = new AgesPhysanimRagdollDesc
                {
                    size = (uint)sizeof(AgesPhysanimRagdollDesc),
                    version = AgesPhysanimH.AGES_PHYSANIM_RAGDOLL_DESC_VERSION,
                    bone_count = (uint)parents.Length,
                    body_count = (uint)bodyArray.Length,
                    shape_count = (uint)shapeArray.Length,
                    joint_count = (uint)jointArray.Length,
                    control_count = (uint)controlArray.Length,
                    profile_count = (uint)profileArray.Length,
                    control_update_count = (uint)updateArray.Length,
                    disabled_pair_count = (uint)pairArray.Length / 2,
                    control_set_count = (uint)controlSetArray.Length,
                    body_set_count = (uint)bodySetArray.Length,
                    filter = new AgesPhysFilter { block_mask = ulong.MaxValue, overlap_mask = ulong.MaxValue },
                    parents = pParents,
                    ref_model = pRef,
                    bone_name_ids = pNames,
                    bodies = pBodies,
                    shapes = pShapes,
                    joints = pJoints,
                    controls = pControls,
                    control_set_names = pControlSets,
                    body_set_names = pBodySets,
                    profiles = pProfiles,
                    control_updates = pUpdates,
                    disabled_pairs = pPairs,
                };
                var copy = &desc;
                return AgesCook.Run($"ragdoll_cook({name})",
                                    writer => PhysAnimSystem.Api.ragdoll_cook(PhysAnimSystem.Context, copy, writer));
            }
        }

        static AgesPhysanimShapeDef Shape(RagdollShape shape)
        {
            var def = new AgesPhysanimShapeDef
            {
                local = PhysAnimConvert.Native(shape.center, Quaternion.Euler(shape.rotation)),
            };
            switch (shape.kind)
            {
                case RagdollShapeKind.Sphere:
                    def.geom = AgesPhysH.AGES_PHYS_GEOM_SPHERE;
                    def.radius = shape.radius;
                    break;
                case RagdollShapeKind.Box:
                    def.geom = AgesPhysH.AGES_PHYS_GEOM_BOX;
                    def.p0 = shape.halfExtents.ToNative();
                    break;
                default:
                    def.geom = AgesPhysH.AGES_PHYS_GEOM_CAPSULE;
                    def.radius = shape.radius;
                    def.p0 = new Vector3(0, -shape.halfHeight, 0).ToNative();
                    def.p1 = new Vector3(0, shape.halfHeight, 0).ToNative();
                    break;
            }
            return def;
        }

        static AgesPhysanimJointDef Joint(RagdollJoint joint, int child, int parent, in AgesTransform childRest,
                                          in AgesTransform parentRest)
        {
            // Joint X is the twist axis, Y the swing2 axis, Z the swing1 axis.
            var twist = joint.twistAxis.normalized;
            var swing = Vector3.ProjectOnPlane(joint.swingAxis, twist).normalized;
            if (twist == Vector3.zero || swing == Vector3.zero)
                throw new InvalidOperationException($"Joint on '{joint.bone}': the axes are zero or parallel.");
            var childFrame = Quaternion.LookRotation(Vector3.Cross(twist, swing), swing);

            var def = new AgesPhysanimJointDef { child_body = child, parent_body = parent };
            def.frame_child = PhysAnimConvert.Native(Vector3.zero, childFrame);
            if (joint.projection) def.flags |= AgesPhysH.AGES_PHYS_JOINT_PROJECTION;
            if (joint.softLimits)
            {
                def.flags |= AgesPhysH.AGES_PHYS_JOINT_SOFT_TWIST | AgesPhysH.AGES_PHYS_JOINT_SOFT_SWING
                           | AgesPhysH.AGES_PHYS_JOINT_SOFT_ANGULAR_ACCEL;
                def.soft_twist_stiffness = def.soft_swing_stiffness = joint.softStiffness;
                def.soft_twist_damping = def.soft_swing_damping = joint.softDamping;
            }
            def.angular_limits = (new Vector3(joint.twist, joint.swing1, joint.swing2) * Mathf.Deg2Rad).ToNative();
            float* limits = stackalloc float[3] { joint.twist, joint.swing1, joint.swing2 };
            for (int k = 0; k < 3; k++)
            {
                def.linear_motion[k] = AgesPhysH.AGES_PHYS_MOTION_LOCKED;
                def.angular_motion[k] = limits[k] <= 0 ? AgesPhysH.AGES_PHYS_MOTION_LOCKED
                    : limits[k] >= 180 ? AgesPhysH.AGES_PHYS_MOTION_FREE : AgesPhysH.AGES_PHYS_MOTION_LIMITED;
            }
            // The child's frame as the parent sees it in the reference pose.
            var toParent = Quaternion.Inverse(parentRest.rot.FromNative());
            def.frame_parent = PhysAnimConvert.Native(toParent * (childRest.pos.FromNative() - parentRest.pos.FromNative()),
                                                      toParent * (childRest.rot.FromNative() * childFrame));
            return def;
        }

        static AgesPhysanimControlUpdate Update(RagdollProfileEntry entry)
        {
            return new AgesPhysanimControlUpdate
            {
                target = AgesCore.NameId(entry.target),
                flags = string.IsNullOrEmpty(entry.target) ? AgesPhysanimH.AGES_PHYSANIM_UPDATE_TARGET_ALL
                    : entry.targetIsSet ? AgesPhysanimH.AGES_PHYSANIM_UPDATE_TARGET_SET : 0u,
                field_mask = AgesPhysanimH.AGES_PHYSANIM_FIELD_ANGULAR_STRENGTH
                    | AgesPhysanimH.AGES_PHYSANIM_FIELD_ANGULAR_DAMPING_RATIO
                    | AgesPhysanimH.AGES_PHYSANIM_FIELD_LINEAR_STRENGTH | AgesPhysanimH.AGES_PHYSANIM_FIELD_MAX_TORQUE,
                data = new AgesPhysanimControlData
                {
                    angular_strength = entry.angularStrength,
                    angular_damping_ratio = entry.angularDamping,
                    linear_strength = entry.linearStrength,
                    max_torque = entry.maxTorque,
                },
            };
        }
    }
}
