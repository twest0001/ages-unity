// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Physics;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.PhysAnim
{
    public enum RagdollSimSpace { World, Component, Bone }

    /// <summary>How a body lies when <see cref="AgesRagdoll.GetUp"/> is called.</summary>
    public enum RagdollFacing { Up = 1, Down = 2, Side = 3, Upright = 4 }

    /// <summary>
    /// One character's physics-driven animation. After the animation is evaluated
    /// the pose is captured, physanim drives the AGES physics bodies toward it, and
    /// the simulated pose is blended back into the bones. The animated pose is put
    /// back at the start of the next frame, so physics never feeds into its own
    /// targets.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Physics Animation/Ragdoll")]
    [Icon("Packages/com.twest.ages.physanim/Editor/Icons/Ragdoll.png")]
    public sealed unsafe class AgesRagdoll : MonoBehaviour
    {
        const int MaxLocalSteps = 4;

        [Tooltip("Ragdoll asset that defines the bodies, joints, controls, and profiles.")]
        public AgesRagdollAsset asset;
        [Tooltip("The object the skeleton's bones are under. Empty: this object.")] public Transform skeletonRoot;
        [Tooltip("Space the ragdoll simulates in: world, this component, or a bone.")]
        public RagdollSimSpace simulationSpace = RagdollSimSpace.World;
        [Tooltip("Simulation Space = Bone. Empty: the first body's bone.")] public string spaceBone;
        [Tooltip("World space only. Empty: the first AGES Physics World.")] public AgesPhysicsWorld world;
        [Tooltip("Start the ragdoll simulation as soon as the component is enabled.")]
        public bool activateOnEnable = true;
        [Range(0, 1), Tooltip("0 = animation, 1 = simulation.")] public float blendWeight = 1f;
        [Tooltip("Collision group of this ragdoll; 0 is the default.")]
        public int collisionGroup;
        [Min(0), Tooltip("Meters in one frame that count as a teleport.")] public float teleportDistance = 2f;
        [Tooltip("Raised by Get Up with the RagdollFacing value.")] public UnityEvent<int> onGetUp = new UnityEvent<int>();

        AgesPhysanimInstance _instance;
        AgesPhysanimLayout _layout;
        AgesPhysWorld _phys;
        bool _ownsWorld;
        Transform[] _bones;
        Vector3[] _localPosition;
        Quaternion[] _localRotation;
        bool[] _written;
        NativeArray<AgesTransform> _pose, _out;
        NativeArray<AgesPhysBody> _bodies;
        NativeArray<AgesPhysJoint> _joints;
        NativeArray<AgesPhysBodyState> _states, _previous;
        NativeArray<AgesPhysBodyCmd> _commands;
        NativeArray<AgesPhysJointTarget> _targets;
        NativeArray<AgesPhysanimJointUpdate> _updates;
        Vector3 _lastPosition;
        uint _lastStep;
        float _accumulator, _despawnAt = -1f;
        bool _reset, _keepBodies;

        public bool IsActive => _instance.id != 0;
        public AgesPhysanimInstance Instance => _instance;
        public int BodyCount => IsActive ? (int)_layout.body_count : 0;
        public Transform Root => skeletonRoot != null ? skeletonRoot : transform;

        void OnEnable()
        {
            PhysAnimLoop.Add(this);
            if (activateOnEnable && Application.isPlaying) Activate();
        }

        void OnDisable()
        {
            PhysAnimLoop.Remove(this);
            RestorePose();
            Despawn();
        }

        // ---- API -------------------------------------------------------------

        /// <summary>Creates the bodies at the current pose and blends physics in.</summary>
        public void Activate(float blendTime = 0f)
        {
            _despawnAt = -1f;
            bool fresh = !IsActive;
            if (fresh) Spawn();
            if (!IsActive) return;
            if (fresh && blendTime > 0f) Blend(0f, 0f); // a new instance starts fully blended
            Blend(blendWeight, blendTime);
        }

        /// <summary>Blends back to the animation over `blendTime` seconds, then removes the bodies.</summary>
        public void Deactivate(float blendTime = 0.2f)
        {
            if (!IsActive) return;
            if (blendTime <= 0f)
            {
                RestorePose();
                Despawn();
                return;
            }
            Blend(0f, blendTime);
            _despawnAt = Time.time + blendTime;
        }

        /// <summary>Ramps the physics blend weight of every body.</summary>
        public void Blend(float weight, float duration)
        {
            if (!IsActive) return;
            Check(PhysAnimSystem.Api.blend(PhysAnimSystem.Context, _instance, 0, AgesPhysanimH.AGES_PHYSANIM_UPDATE_TARGET_ALL,
                                           Mathf.Clamp01(weight), Mathf.Max(0f, duration), AgesAnimTypesH.AGES_EASE_CUBIC), "blend");
        }

        /// <summary>Every body becomes simulated and the controls go slack: a full ragdoll.</summary>
        public void Drop()
        {
            if (!IsActive || _despawnAt >= 0f) Activate();
            if (!IsActive) return;
            var movement = new AgesPhysanimModifierUpdate
            {
                flags = AgesPhysanimH.AGES_PHYSANIM_UPDATE_TARGET_ALL,
                field_mask = AgesPhysanimH.AGES_PHYSANIM_MODFIELD_MOVEMENT,
                data = new AgesPhysanimModifierData { movement = AgesPhysanimH.AGES_PHYSANIM_MOVEMENT_SIMULATED },
            };
            Check(PhysAnimSystem.Api.modifiers_set(PhysAnimSystem.Context, _instance, &movement, 1), "modifiers_set");
            if (_layout.control_count > 0)
            {
                var slack = new AgesPhysanimControlUpdate
                {
                    flags = AgesPhysanimH.AGES_PHYSANIM_UPDATE_TARGET_ALL,
                    field_mask = AgesPhysanimH.AGES_PHYSANIM_CONTROL_ENABLED << 16,
                };
                Check(PhysAnimSystem.Api.controls_set(PhysAnimSystem.Context, _instance, &slack, 1), "controls_set");
            }
            Blend(1f, 0.1f);
        }

        /// <summary>A hit at `point` with `impulse` (world) on a bone: its controls weaken and recover.</summary>
        public void Hit(string bone, Vector3 impulse, Vector3 point, float strengthScale = 0.3f, bool includeChildren = true)
        {
            if (!IsActive || _despawnAt >= 0f) Activate();
            if (!IsActive) return;
            var desc = new AgesPhysanimReactDesc
            {
                size = (uint)sizeof(AgesPhysanimReactDesc),
                version = AgesPhysanimH.AGES_PHYSANIM_REACT_DESC_VERSION,
                body = AgesCore.NameId(bone),
                flags = includeChildren ? AgesPhysanimH.AGES_PHYSANIM_REACT_BELOW : 0u,
                strength_scale = strengthScale,
                blend_weight = 1f,
                attack = 0.05f,
                hold = 0.15f,
                release = 0.6f,
                impulse = impulse.ToNative(),
                point = point.ToNative(),
            };
            Check(PhysAnimSystem.Api.react(PhysAnimSystem.Context, _instance, &desc), $"react({bone})");
        }

        /// <summary>
        /// Moves the character to where the body lies, turned to match it, raises
        /// <see cref="onGetUp"/> and blends physics out so a get-up animation shows.
        /// </summary>
        public RagdollFacing GetUp(float blendTime = 0.4f)
        {
            if (!IsActive) return RagdollFacing.Upright;
            var recovery = new AgesPhysanimRecovery
            {
                size = (uint)sizeof(AgesPhysanimRecovery),
                version = AgesPhysanimH.AGES_PHYSANIM_RECOVERY_VERSION,
            };
            var component = ComponentTransform();
            if (!Check(PhysAnimSystem.Api.instance_recovery(PhysAnimSystem.Context, _instance, &component,
                    (AgesPhysBodyState*)_states.GetUnsafeReadOnlyPtr(), (uint)_states.Length, &recovery), "instance_recovery"))
                return RagdollFacing.Upright;
            var at = recovery.root.pos.FromNative();
            var up = -UnityEngine.Physics.gravity.normalized;
            if (up == Vector3.zero) up = Vector3.up;
            // Keep the character's height; the get-up animation owns it.
            at += up * Vector3.Dot(Root.position - at, up);
            // Local-space bodies move with the character, so only World space moves it.
            if (!_ownsWorld)
            {
                Root.SetPositionAndRotation(at, recovery.root.rot.FromNative());
                _keepBodies = true; // the character moved to the bodies, not the bodies with it
            }
            var facing = (RagdollFacing)recovery.facing;
            onGetUp.Invoke(recovery.facing);
            Deactivate(blendTime);
            return facing;
        }

        /// <summary>Applies a profile of the asset by name; null or empty restores the asset's defaults.</summary>
        public void ApplyProfile(string profile)
        {
            if (!IsActive) return;
            uint id = string.IsNullOrEmpty(profile) ? 0u : AgesCore.NameId(profile);
            Check(PhysAnimSystem.Api.profile_apply(PhysAnimSystem.Context, _instance, id), $"profile_apply({profile})");
        }

        /// <summary>Strength (Hz) and damping ratio of one control's angular drive.</summary>
        public void SetControl(string control, float angularStrength, float angularDamping = 1f)
        {
            if (!IsActive) return;
            var update = new AgesPhysanimControlUpdate
            {
                target = AgesCore.NameId(control),
                field_mask = AgesPhysanimH.AGES_PHYSANIM_FIELD_ANGULAR_STRENGTH
                    | AgesPhysanimH.AGES_PHYSANIM_FIELD_ANGULAR_DAMPING_RATIO,
                data = new AgesPhysanimControlData { angular_strength = angularStrength, angular_damping_ratio = angularDamping },
            };
            Check(PhysAnimSystem.Api.controls_set(PhysAnimSystem.Context, _instance, &update, 1), $"controls_set({control})");
        }

        /// <summary>The controls' current data and last targets, for tools.</summary>
        public AgesPhysanimControlState[] ControlStates()
        {
            var states = new AgesPhysanimControlState[IsActive ? _layout.control_count : 0];
            if (states.Length == 0) return states;
            uint count;
            fixed (AgesPhysanimControlState* p = states)
                Check(PhysAnimSystem.Api.instance_controls(PhysAnimSystem.Context, _instance, p, (uint)states.Length, &count),
                      "instance_controls");
            return states;
        }

        bool Check(int result, string what)
        {
            if (result >= 0) return true;
            Debug.LogWarning($"[ages:physanim] {name}: {what}: {AgesCore.ResultName(result)}", this);
            return false;
        }

        // ---- spawn -----------------------------------------------------------

        void Spawn()
        {
            if (asset == null || asset.skeleton == null || !asset.IsCooked)
            {
                Debug.LogWarning($"[ages:physanim] {name}: needs a cooked Ragdoll asset with a skeleton.", this);
                return;
            }
            PhysAnimSystem.Ensure(asset);
            PhysSystem.Open();
            _bones = asset.skeleton.Bind(Root);
            for (int i = 0; i < _bones.Length; i++)
                if (_bones[i] == null)
                {
                    Debug.LogWarning($"[ages:physanim] {name}: bone '{asset.skeleton.boneNames[i]}' is missing.", this);
                    return;
                }
            CreateWorld();

            var desc = new AgesPhysanimInstanceDesc
            {
                size = (uint)sizeof(AgesPhysanimInstanceDesc),
                version = AgesPhysanimH.AGES_PHYSANIM_INSTANCE_DESC_VERSION,
                ragdoll = asset.Id,
                sim_space = (int)simulationSpace,
                scale = Mathf.Abs(Root.lossyScale.x),
                collision_group = collisionGroup,
            };
            if (simulationSpace == RagdollSimSpace.Bone)
                desc.space_bone = asset.skeleton.FindBone(string.IsNullOrEmpty(spaceBone) ? asset.SortedBodies()[0].body.bone : spaceBone);
            AgesPhysanimInstance instance;
            if (!Check(PhysAnimSystem.Api.instance_create(PhysAnimSystem.Context, &desc, &instance), "instance_create"))
            {
                Despawn(); // a local world was already made
                return;
            }
            _instance = instance;

            var layout = new AgesPhysanimLayout
            {
                size = (uint)sizeof(AgesPhysanimLayout),
                version = AgesPhysanimH.AGES_PHYSANIM_LAYOUT_VERSION,
            };
            Check(PhysAnimSystem.Api.instance_layout(PhysAnimSystem.Context, _instance, &layout), "instance_layout");
            _layout = layout;
            Allocate();
            Capture();

            var component = ComponentTransform();
            var pose = (AgesTransform*)_pose.GetUnsafeReadOnlyPtr();
            var bodies = (AgesPhysBody*)_bodies.GetUnsafePtr();
            var bodyDescs = new AgesPhysBodyDesc[layout.body_count];
            var shapes = new AgesPhysShapeDesc[layout.shape_count];
            fixed (AgesPhysBodyDesc* pBodies = bodyDescs)
            fixed (AgesPhysShapeDesc* pShapes = shapes)
            {
                if (!Check(PhysAnimSystem.Api.instance_build_bodies(PhysAnimSystem.Context, _instance, &component, pose,
                        pBodies, layout.body_count, pShapes, layout.shape_count), "instance_build_bodies")
                    || !Check(PhysSystem.Api.bodies_create(PhysSystem.Context, _phys, pBodies, layout.body_count, bodies),
                              "bodies_create"))
                {
                    Despawn();
                    return;
                }
            }
            Check(PhysAnimSystem.Api.instance_bind_bodies(PhysAnimSystem.Context, _instance, bodies, layout.body_count), "bind_bodies");

            if (layout.disabled_pair_count > 0)
            {
                var pairs = new AgesPhysBody[layout.disabled_pair_count * 2];
                uint count;
                fixed (AgesPhysBody* p = pairs)
                {
                    Check(PhysAnimSystem.Api.instance_disabled_pairs(PhysAnimSystem.Context, _instance, p,
                          layout.disabled_pair_count, &count), "disabled_pairs");
                    Check(PhysSystem.Api.collision_ignore(PhysSystem.Context, _phys, p, count, 1), "collision_ignore");
                }
            }

            if (layout.joint_total > 0)
            {
                var jointDescs = new AgesPhysJointDesc[layout.joint_total];
                fixed (AgesPhysJointDesc* p = jointDescs)
                {
                    Check(PhysAnimSystem.Api.instance_build_joints(PhysAnimSystem.Context, _instance, p, layout.joint_total),
                          "instance_build_joints");
                    for (int i = 0; i < jointDescs.Length; i++)
                    {
                        AgesPhysJoint joint;
                        Check(PhysSystem.Api.joint_create(PhysSystem.Context, _phys, p + i, &joint), "joint_create");
                        _joints[i] = joint;
                    }
                }
                Check(PhysAnimSystem.Api.instance_bind_joints(PhysAnimSystem.Context, _instance,
                      (AgesPhysJoint*)_joints.GetUnsafePtr(), layout.joint_total), "bind_joints");
            }
            ReadStates();
            _previous.CopyFrom(_states);
            _reset = true;
            _lastPosition = Root.position;
            _lastStep = _ownsWorld ? 0 : world.StepCount;
            _accumulator = 0f;
        }

        void CreateWorld()
        {
            _ownsWorld = simulationSpace != RagdollSimSpace.World;
            if (_ownsWorld)
            {
                // A local world has no gravity: physanim adds it in the moving frame.
                var desc = new AgesPhysWorldDesc
                {
                    size = (uint)sizeof(AgesPhysWorldDesc),
                    version = AgesPhysH.AGES_PHYS_WORLD_DESC_VERSION,
                    flags = AgesPhysH.AGES_PHYS_WORLD_EXPLICIT_GRAVITY,
                    collision_cull_distance = -1f,
                };
                AgesPhysWorld created;
                PhysSystem.Handle.Complete();
                AgesCore.Check(PhysSystem.Api.world_create(PhysSystem.Context, &desc, &created), "world_create");
                _phys = created;
                return;
            }
            if (world == null) world = AgesPhysicsWorld.Default;
            if (world == null) world = new GameObject("AGES Physics World").AddComponent<AgesPhysicsWorld>();
            world.Build();
            _phys = world.Handle;
        }

        void Allocate()
        {
            int bones = (int)_layout.bone_count, bodies = (int)_layout.body_count, controls = (int)_layout.control_count;
            _localPosition = new Vector3[bones];
            _localRotation = new Quaternion[bones];
            _written = new bool[bones];
            _pose = new NativeArray<AgesTransform>(bones, Allocator.Persistent);
            _out = new NativeArray<AgesTransform>(bones, Allocator.Persistent);
            _bodies = new NativeArray<AgesPhysBody>(bodies, Allocator.Persistent);
            _joints = new NativeArray<AgesPhysJoint>((int)_layout.joint_total, Allocator.Persistent);
            _states = new NativeArray<AgesPhysBodyState>(bodies, Allocator.Persistent);
            _previous = new NativeArray<AgesPhysBodyState>(bodies, Allocator.Persistent);
            _commands = new NativeArray<AgesPhysBodyCmd>((int)_layout.command_capacity, Allocator.Persistent);
            _targets = new NativeArray<AgesPhysJointTarget>(controls, Allocator.Persistent);
            _updates = new NativeArray<AgesPhysanimJointUpdate>(controls, Allocator.Persistent);
        }

        bool WorldAlive => PhysSystem.IsAttached && _phys.id != 0
            && (_ownsWorld || world != null && world.IsBuilt && world.Handle.id == _phys.id);

        void Despawn()
        {
            if (WorldAlive)
            {
                PhysSystem.Handle.Complete();
                if (_joints.IsCreated)
                    foreach (var joint in _joints)
                        if (joint.id != 0) PhysSystem.Api.joint_destroy(PhysSystem.Context, _phys, joint);
                if (_bodies.IsCreated && _bodies.Length > 0 && _bodies[0].id != 0)
                    PhysSystem.Api.bodies_destroy(PhysSystem.Context, _phys, (AgesPhysBody*)_bodies.GetUnsafePtr(), (uint)_bodies.Length);
                if (_ownsWorld) PhysSystem.Api.world_destroy(PhysSystem.Context, _phys);
            }
            if (_instance.id != 0 && PhysAnimSystem.Handle.IsAttached)
                PhysAnimSystem.Api.instance_destroy(PhysAnimSystem.Context, _instance);
            _instance = default;
            _phys = default;
            _despawnAt = -1f;
            if (_pose.IsCreated) _pose.Dispose();
            if (_out.IsCreated) _out.Dispose();
            if (_bodies.IsCreated) _bodies.Dispose();
            if (_joints.IsCreated) _joints.Dispose();
            if (_states.IsCreated) _states.Dispose();
            if (_previous.IsCreated) _previous.Dispose();
            if (_commands.IsCreated) _commands.Dispose();
            if (_targets.IsCreated) _targets.Dispose();
            if (_updates.IsCreated) _updates.Dispose();
        }

        // ---- frame (called by PhysAnimLoop) -----------------------------------

        AgesTransform ComponentTransform()
        {
            Root.GetPositionAndRotation(out var position, out var rotation);
            return PhysAnimConvert.Native(position, rotation);
        }

        /// <summary>The animated pose in model space (relative to the root, scale dropped).</summary>
        void Capture()
        {
            Root.GetPositionAndRotation(out var position, out var rotation);
            var inverse = Quaternion.Inverse(rotation);
            _pose[0] = PhysAnimConvert.Native(Vector3.zero, Quaternion.identity);
            for (int i = 1; i < _bones.Length; i++)
            {
                var bone = _bones[i];
                bone.GetLocalPositionAndRotation(out _localPosition[i], out _localRotation[i]);
                bone.GetPositionAndRotation(out var p, out var q);
                _pose[i] = PhysAnimConvert.Native(inverse * (p - position), inverse * q);
            }
        }

        internal void RestorePose()
        {
            if (_written == null) return;
            for (int i = 1; i < _written.Length; i++)
            {
                if (!_written[i]) continue;
                _written[i] = false;
                if (_bones[i] != null) _bones[i].SetLocalPositionAndRotation(_localPosition[i], _localRotation[i]);
            }
        }

        void ReadStates()
        {
            PhysSystem.Handle.Complete();
            PhysSystem.Api.bodies_get_state(PhysSystem.Context, _phys, (AgesPhysBody*)_bodies.GetUnsafePtr(), (uint)_bodies.Length,
                                            (AgesPhysBodyState*)_states.GetUnsafePtr());
        }

        AgesPhysanimPreItem PreItem(float dt, uint flags, Vector3 gravity) => new AgesPhysanimPreItem
        {
            instance = _instance,
            dt = dt,
            flags = flags,
            component = ComponentTransform(),
            gravity = gravity.ToNative(),
            pose_model = (AgesTransform*)_pose.GetUnsafePtr(),
            body_states = (AgesPhysBodyState*)_states.GetUnsafePtr(),
            out_commands = (AgesPhysBodyCmd*)_commands.GetUnsafePtr(),
            out_targets = (AgesPhysJointTarget*)_targets.GetUnsafePtr(),
            out_joint_updates = (AgesPhysanimJointUpdate*)_updates.GetUnsafePtr(),
            command_capacity = (uint)_commands.Length,
            target_capacity = (uint)_targets.Length,
            joint_update_capacity = (uint)_updates.Length,
        };

        /// <summary>Sends what pre_range wrote to the phys world.</summary>
        internal void Apply(in AgesPhysanimPreItem item)
        {
            if (!Check(item.result, "pre_range")) return;
            PhysSystem.Handle.Complete();
            if (item.command_count > 0)
                Check(PhysSystem.Api.bodies_apply(PhysSystem.Context, _phys, item.out_commands, item.command_count), "bodies_apply");
            for (int i = 0; i < item.joint_update_count; i++)
            {
                var update = item.out_joint_updates + i;
                Check(PhysSystem.Api.joint_set(PhysSystem.Context, _phys, update->joint, &update->desc), "joint_set");
            }
            if (item.target_count > 0)
                Check(PhysSystem.Api.joints_set_targets(PhysSystem.Context, _phys, item.out_targets, item.target_count),
                      "joints_set_targets");
        }

        uint FrameFlags()
        {
            uint flags = _reset ? AgesPhysanimH.AGES_PHYSANIM_FRAME_RESET : 0u;
            var position = Root.position;
            if (!_reset && !_keepBodies && (position - _lastPosition).magnitude > teleportDistance)
                flags |= AgesPhysanimH.AGES_PHYSANIM_FRAME_TELEPORT;
            _lastPosition = position;
            _reset = _keepBodies = false;
            return flags;
        }

        /// <summary>
        /// Captures the pose. Local spaces are stepped here; for the shared world
        /// returns true with the pre_range item when the world has stepped since the
        /// last one, so forces and targets are sent once per physics step.
        /// </summary>
        internal bool Begin(out AgesPhysanimPreItem item)
        {
            item = default;
            if (!IsActive) return false;
            if (_despawnAt >= 0f && Time.time >= _despawnAt || !WorldAlive)
            {
                bool respawn = _despawnAt < 0f;
                Despawn();
                if (respawn) Spawn(); // the world was rebuilt
                if (!IsActive) return false;
                Blend(blendWeight, 0f);
            }
            Capture();
            float step = Time.fixedDeltaTime;
            if (_ownsWorld)
            {
                _accumulator = Mathf.Min(_accumulator + Time.deltaTime, step * MaxLocalSteps);
                while (_accumulator >= step)
                {
                    _accumulator -= step;
                    var local = PreItem(step, FrameFlags(), UnityEngine.Physics.gravity);
                    PhysAnimSystem.Api.pre_range(PhysAnimSystem.Context, &local, 0, 1);
                    Apply(local);
                    var desc = new AgesPhysStepDesc
                    {
                        size = (uint)sizeof(AgesPhysStepDesc),
                        version = AgesPhysH.AGES_PHYS_STEP_DESC_VERSION,
                        dt = step,
                        substeps = 1,
                    };
                    Check(PhysSystem.Api.world_step(PhysSystem.Context, _phys, &desc), "world_step");
                    _previous.CopyFrom(_states);
                    ReadStates();
                }
                return false;
            }
            uint steps = world.StepCount - _lastStep;
            if (steps == 0 && !_reset) return false;
            _lastStep = world.StepCount;
            if (steps > 0)
            {
                _previous.CopyFrom(_states);
                ReadStates();
            }
            item = PreItem(step * Mathf.Max(1, (int)steps), FrameFlags(), world.Gravity);
            return true;
        }

        internal AgesPhysanimPostItem PostItem()
        {
            float step = Time.fixedDeltaTime;
            float alpha = step <= 0f ? 1f : _ownsWorld ? Mathf.Clamp01(_accumulator / step)
                : Mathf.Clamp01((Time.time - Time.fixedTime) / step);
            return new AgesPhysanimPostItem
            {
                instance = _instance,
                alpha = alpha,
                component = ComponentTransform(),
                pose_model = (AgesTransform*)_pose.GetUnsafePtr(),
                body_states = (AgesPhysBodyState*)_states.GetUnsafePtr(),
                prev_body_states = (AgesPhysBodyState*)_previous.GetUnsafePtr(),
                out_pose_model = (AgesTransform*)_out.GetUnsafePtr(),
            };
        }

        /// <summary>Writes the blended pose into the bones that differ from the animation.</summary>
        internal void WriteBack(int result)
        {
            if (!Check(result, "post_range")) return;
            Root.GetPositionAndRotation(out var position, out var rotation);
            var pose = (AgesTransform*)_pose.GetUnsafeReadOnlyPtr();
            var blended = (AgesTransform*)_out.GetUnsafeReadOnlyPtr();
            for (int i = 1; i < _bones.Length; i++) // parents come before children
            {
                int parent = asset.skeleton.parents[i];
                bool moved = parent > 0 && _written[parent];
                if (!moved && UnsafeUtility.MemCmp(pose + i, blended + i, sizeof(AgesTransform)) == 0) continue;
                _bones[i].SetPositionAndRotation(position + rotation * blended[i].pos.FromNative(),
                                                 rotation * blended[i].rot.FromNative());
                _written[i] = true;
            }
        }
    }
}
