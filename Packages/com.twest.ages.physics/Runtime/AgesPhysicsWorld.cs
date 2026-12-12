// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.Physics
{
    public enum AgesGravity { UnityGravity, Custom, None }

    /// <summary>
    /// The second physics world, beside Unity's. One per scene. It owns the native
    /// world, steps it inside FixedUpdate (after scripts' FixedUpdate), writes body
    /// transforms back and raises contact events. Bodies and colliders find it by
    /// themselves; if a scene has none, one is created.
    ///
    /// Edit-mode tools can drive it by hand: Build(), Simulate(dt), Teardown().
    /// </summary>
    [AddComponentMenu("AGES/Physics/AGES Physics World")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(-32000)]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/World.png")]
    public sealed unsafe class AgesPhysicsWorld : MonoBehaviour
    {
        [Range(1, 16), Tooltip("Equal sub-steps per fixed step.")] public int substeps = 1;
        [Range(1, 64)] public int positionIterations = 8;
        [Range(0, 32)] public int velocityIterations = 1;
        [Range(0, 32)] public int projectionIterations = 1;
        [Tooltip("Where gravity comes from: Unity's physics settings, the custom value below, or none.")]
        public AgesGravity gravityMode = AgesGravity.UnityGravity;
        [Tooltip("m/s², with Gravity Mode = Custom.")] public Vector3 customGravity = new Vector3(0, -9.81f, 0);
        [Min(0), Tooltip("Fastest the solver pushes overlapping bodies apart, m/s. 0 = unlimited.")] public float maxDepenetrationSpeed;
        [Tooltip("Resting bodies stop simulating until something touches them.")] public bool allowSleeping = true;
        [Tooltip("Sweep fast bodies so they cannot tunnel through thin walls.")]
        public bool continuousCollision = true;
        [Tooltip("Never fan the step out over worker threads.")] public bool serial;
        [Min(0), Tooltip("Contact Begin needs at least this normal impulse, kg·m/s.")] public float contactImpulseThreshold;
        [Tooltip("Step in FixedUpdate. Off: call Simulate yourself.")] public bool autoSimulate = true;
        [Tooltip("Channels and presets. None: the project's settings.")] public AgesCollisionSettings collisionSettings;

        const byte SlotNested = 1, SlotDirty = 8, SlotNoWrite = 16;
        const int SlotModeShift = 1;

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly List<AgesPhysicsWorld> s_Worlds = new List<AgesPhysicsWorld>();
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static ulong s_NextUser = 1;

        /// <summary>Worlds that currently exist in the library.</summary>
        public static IReadOnlyList<AgesPhysicsWorld> Worlds => s_Worlds;
        public static AgesPhysicsWorld Default => s_Worlds.Count > 0 ? s_Worlds[0] : null;

        AgesPhysWorld _world;
        public bool IsBuilt => _world.id != 0;
        public AgesPhysWorld Handle => _world;

        readonly List<PhysBody> _bodies = new List<PhysBody>();                 // index = slot
        readonly Dictionary<ulong, PhysBody> _byHandle = new Dictionary<ulong, PhysBody>();
        readonly Dictionary<Transform, PhysBody> _staticByTransform = new Dictionary<Transform, PhysBody>();
        readonly List<PhysBody> _pending = new List<PhysBody>();
        readonly List<PhysBody> _dirty = new List<PhysBody>();
        readonly List<AgesPhysBody> _destroy = new List<AgesPhysBody>();
        readonly List<PhysBody> _nested = new List<PhysBody>();
        readonly List<(PhysBody body, AgesPhysBodyCmd cmd)> _commands = new List<(PhysBody, AgesPhysBodyCmd)>();
        readonly List<AgesJoint> _joints = new List<AgesJoint>();
        readonly Dictionary<ulong, AgesJoint> _jointByHandle = new Dictionary<ulong, AgesJoint>();
        readonly List<AgesPhysJointTarget> _targets = new List<AgesPhysJointTarget>();
        readonly ShapeBuilder _builder = new ShapeBuilder();

        TransformAccessArray _transforms;
        NativeList<Pose> _previous, _current, _written;
        NativeList<byte> _slotFlags;
        NativeList<byte> _changed;
        NativeList<Pose> _found;
        NativeArray<AgesPhysBody> _movedBodies;
        NativeArray<AgesTransform> _movedPoses;
        NativeArray<AgesPhysEvent> _events;
        readonly List<int> _lastMoved = new List<int>();
        bool _anyInterpolated;
        AgesPhysWorldDesc _desc;

        public uint StepCount { get; private set; }
        public double LastStepMilliseconds { get; private set; }
        public int BodyCount => _byHandle.Count;
        public int JointCount => _jointByHandle.Count;
        public IReadOnlyList<AgesJoint> Joints => _joints;

        /// <summary>Every event the library reported, after the per-component callbacks.</summary>
        public event Action<AgesPhysEvent> onEvent;
        /// <summary>Each step, after moved transforms are synced and before commands are sent: set kinematic targets here.</summary>
        public event Action<AgesPhysicsWorld, float> beforeStep;
        /// <summary>Each step, after the step's events were dispatched.</summary>
        public event Action<AgesPhysicsWorld, float> afterStep;
        /// <summary>The character query provider's pointers changed (before a swap or destroy, and again after re-creation).</summary>
        public event Action<AgesPhysicsWorld> ProviderInvalidated;

        uint _providerFlags;
        bool _providerWanted;

        static readonly ProfilerMarker s_StepMarker = new ProfilerMarker("Ages.Physics.Step");
        static readonly ProfilerMarker s_SyncMarker = new ProfilerMarker("Ages.Physics.SyncTransforms");
        static readonly ProfilerMarker s_WriteMarker = new ProfilerMarker("Ages.Physics.WriteTransforms");

        static ref AgesPhysApi Api => ref PhysSystem.Api;

        public AgesCollisionSettings Settings => collisionSettings != null ? collisionSettings : AgesCollisionSettings.ProjectDefault;

        // ---- lifetime -------------------------------------------------------------

        void OnEnable()
        {
            if (Application.isPlaying)
            {
                PhysicsLoop.Install();
                Build();
            }
        }

        void OnDisable() => Teardown();

        void OnValidate()
        {
            if (IsBuilt) ApplyDesc();
        }

        /// <summary>The world for a GameObject: one in its scene, else any, else a new one (when `create`).</summary>
        internal static AgesPhysicsWorld For(GameObject go, bool create)
        {
            var scene = go.scene;
            foreach (var w in s_Worlds)
                if (w != null && w.gameObject.scene == scene) return w;
            foreach (var w in FindObjectsByType<AgesPhysicsWorld>())
                if (w.isActiveAndEnabled && w.gameObject.scene == scene)
                {
                    w.Build();
                    return w;
                }
            if (Default != null) return Default;
            if (!create) return null;
            var created = new GameObject("AGES Physics World");
            if (scene.IsValid() && scene.isLoaded) UnityEngine.SceneManagement.SceneManager.MoveGameObjectToScene(created, scene);
            var world = created.AddComponent<AgesPhysicsWorld>();
            world.Build();
            return world;
        }

        /// <summary>Creates the native world and registers every AGES body and collider that belongs to it.</summary>
        public void Build()
        {
            if (IsBuilt) return;
            PhysSystem.Open();
            PhysSystem.Handle.Complete();
            _desc = MakeDesc();
            var desc = _desc;
            AgesPhysWorld world;
            AgesCore.Check(Api.world_create(PhysSystem.Context, &desc, &world), "world_create");
            _world = world;
            s_Worlds.Add(this);
            _transforms = new TransformAccessArray(64);
            _previous = new NativeList<Pose>(64, Allocator.Persistent);
            _current = new NativeList<Pose>(64, Allocator.Persistent);
            _written = new NativeList<Pose>(64, Allocator.Persistent);
            _slotFlags = new NativeList<byte>(64, Allocator.Persistent);
            _changed = new NativeList<byte>(64, Allocator.Persistent);
            _found = new NativeList<Pose>(64, Allocator.Persistent);
            _events = new NativeArray<AgesPhysEvent>(512, Allocator.Persistent);
            StepCount = 0;
            _stepContactsAt = -1;
            PhysSystem.ProviderInvalidated += OnProviderInvalidated;
            PhysSystem.Swapped += OnSwapped;
            Collect();
        }

        /// <summary>Registers bodies, colliders and joints already in the scene (build, and edit-mode tools).</summary>
        public void Collect()
        {
            var scene = gameObject.scene;
            foreach (var b in InHierarchyOrder<AgesBody>(scene))
                if (b.isActiveAndEnabled && b.Record == null) AddBody(b);
            foreach (var c in InHierarchyOrder<AgesCollider>(scene))
                if (c.isActiveAndEnabled && c.Record == null) AddCollider(c);
            foreach (var j in InHierarchyOrder<AgesJoint>(scene))
                if (j.isActiveAndEnabled && j.World == null) AddJoint(j);
        }

        /// <summary>
        /// The scene's components root by root, depth first. Bodies are created in this
        /// order, so the same scene simulates the same way every time.
        /// </summary>
        internal static List<T> InHierarchyOrder<T>(UnityEngine.SceneManagement.Scene scene) where T : Component
        {
            var all = new List<T>();
            var found = new List<T>();
            foreach (var root in scene.GetRootGameObjects())
            {
                root.GetComponentsInChildren(false, found);
                all.AddRange(found);
            }
            return all;
        }

        /// <summary>Destroys the native world. Component state is kept; Build() makes it again.</summary>
        public void Teardown()
        {
            if (!IsBuilt) return;
            PhysSystem.ProviderInvalidated -= OnProviderInvalidated;
            PhysSystem.Swapped -= OnSwapped;
            if (_providerWanted) ProviderInvalidated?.Invoke(this);
            _providerWanted = false;
            if (PhysSystem.IsAttached)
            {
                PhysSystem.Handle.Complete();
                Api.world_destroy(PhysSystem.Context, _world);
            }
            _world = default;
            foreach (var b in _bodies) Forget(b);
            foreach (var b in _pending) Forget(b);
            foreach (var j in _joints)
                if (j != null) j.Detached();
            _bodies.Clear();
            _byHandle.Clear();
            _staticByTransform.Clear();
            _pending.Clear();
            _dirty.Clear();
            _destroy.Clear();
            _nested.Clear();
            _commands.Clear();
            _joints.Clear();
            _jointByHandle.Clear();
            _targets.Clear();
            _lastMoved.Clear();
            _transforms.Dispose();
            _previous.Dispose();
            _current.Dispose();
            _written.Dispose();
            _slotFlags.Dispose();
            _changed.Dispose();
            _found.Dispose();
            _events.Dispose();
            if (_movedBodies.IsCreated) _movedBodies.Dispose();
            if (_movedPoses.IsCreated) _movedPoses.Dispose();
            s_Worlds.Remove(this);
            if (s_Worlds.Count == 0)
            {
                GeometryCache.Clear();
                PhysSystem.ReleaseAssets();
            }
        }

        static void Forget(PhysBody b)
        {
            b.Handle = default;
            b.Slot = -1;
            foreach (var s in b.Sources)
                if (s is AgesCollider c) c.Record = null;
            if (b.Body != null) b.Body.Record = null;
        }

        public static void TeardownAll()
        {
            for (int i = s_Worlds.Count - 1; i >= 0; i--)
                if (s_Worlds[i] != null) s_Worlds[i].Teardown();
            s_Worlds.Clear();
        }

        internal static void CompleteAllJobs()
        {
            // Query jobs register on the system handle; the world's own jobs complete in place.
            PhysSystem.Handle.Complete();
        }

        // ---- description -------------------------------------------------------------

        public Vector3 Gravity => gravityMode == AgesGravity.UnityGravity ? UnityEngine.Physics.gravity
                                  : gravityMode == AgesGravity.Custom ? customGravity : Vector3.zero;

        AgesPhysWorldDesc MakeDesc()
        {
            uint flags = AgesPhysH.AGES_PHYS_WORLD_EXPLICIT_GRAVITY;
            if (serial) flags |= AgesPhysH.AGES_PHYS_WORLD_SERIAL;
            if (!allowSleeping) flags |= AgesPhysH.AGES_PHYS_WORLD_NO_SLEEP;
            if (!continuousCollision) flags |= AgesPhysH.AGES_PHYS_WORLD_NO_CCD;
            return new AgesPhysWorldDesc
            {
                size = (uint)sizeof(AgesPhysWorldDesc),
                version = AgesPhysH.AGES_PHYS_WORLD_DESC_VERSION,
                gravity = Gravity.ToAges(),
                flags = flags,
                position_iterations = (uint)positionIterations,
                velocity_iterations = (uint)velocityIterations,
                projection_iterations = (uint)projectionIterations,
                max_depenetration_speed = maxDepenetrationSpeed,
                collision_cull_distance = -1f,
                contact_event_threshold = contactImpulseThreshold,
            };
        }

        void ApplyDesc()
        {
            var desc = MakeDesc();
            if (UnsafeUtility.MemCmp(UnsafeUtility.AddressOf(ref desc), UnsafeUtility.AddressOf(ref _desc), sizeof(AgesPhysWorldDesc)) == 0)
                return;
            _desc = desc;
            PhysSystem.Handle.Complete();
            AgesCore.Check(Api.world_set_desc(PhysSystem.Context, _world, &desc), "world_set_desc");
        }

        // ---- registration --------------------------------------------------------------

        internal static void Attach(AgesBody body)
        {
            var world = For(body.gameObject, true);
            if (world != null) world.AddBody(body);
        }

        internal static void Attach(AgesCollider collider)
        {
            var world = For(collider.gameObject, true);
            if (world != null) world.AddCollider(collider);
        }

        static AgesBody OwningBody(Component c)
        {
            var body = c.GetComponentInParent<AgesBody>();
            return body != null && body.isActiveAndEnabled ? body : null;
        }

        internal void AddBody(AgesBody body)
        {
            if (!IsBuilt || body.Record != null) return;
            var record = new PhysBody
            {
                World = this, Body = body, Transform = body.transform, Type = (int)body.Type, Pending = true, Depth = BodyDepth(body.transform),
            };
            body.Record = record;
            _pending.Add(record);
            foreach (var c in body.GetComponentsInChildren<AgesCollider>())
                if (c.isActiveAndEnabled && OwningBody(c) == body) Move(c, record);
        }

        void Move(AgesCollider c, PhysBody record)
        {
            if (c.Record == record) return;
            if (c.Record != null) c.Record.World.Detach(c);
            c.Record = record;
            record.Sources.Add(c);
            MarkDirty(record);
        }

        internal void AddCollider(AgesCollider collider)
        {
            if (!IsBuilt) return;
            var body = OwningBody(collider);
            if (body != null)
            {
                AddBody(body);
                if (body.Record != null && body.Record.World == this) Move(collider, body.Record);
                else if (body.Record != null) body.Record.World.AddCollider(collider);
                return;
            }
            if (!_staticByTransform.TryGetValue(collider.transform, out var record))
            {
                record = new PhysBody { World = this, Transform = collider.transform, Pending = true, Depth = BodyDepth(collider.transform) };
                _staticByTransform[collider.transform] = record;
                _pending.Add(record);
            }
            Move(collider, record);
        }

        /// <summary>Adds geometry that has no AGES component of its own (the mirror of Unity colliders).</summary>
        internal PhysBody AddSource(IShapeSource source, Transform frame, int type)
        {
            var record = new PhysBody { World = this, Transform = frame, Type = type, Pending = true, Depth = BodyDepth(frame) };
            record.Sources.Add(source);
            _pending.Add(record);
            return record;
        }

        static int BodyDepth(Transform t)
        {
            int depth = 0;
            for (var p = t.parent; p != null; p = p.parent)
                if (p.TryGetComponent<AgesBody>(out _)) depth++;
            return depth;
        }

        internal void MarkDirty(PhysBody record)
        {
            if (record.Removed || record.Dirty) return;
            record.Dirty = true;
            _dirty.Add(record);
        }

        internal void Detach(AgesCollider collider)
        {
            var record = collider.Record;
            if (record == null) return;
            collider.Record = null;
            record.Sources.Remove(collider);
            if (record.Sources.Count == 0 && record.Body == null) RemoveBody(record);
            else MarkDirty(record);
        }

        internal void Detach(AgesBody body)
        {
            var record = body.Record;
            if (record == null) return;
            foreach (var s in record.Sources)
                if (s is AgesCollider c) c.Record = null;
            record.Sources.Clear();
            body.Record = null;
            RemoveBody(record);
        }

        internal void RemoveBody(PhysBody record)
        {
            if (record.Removed) return;
            record.Removed = true;
            if (record.Body == null && record.Transform != null &&
                _staticByTransform.TryGetValue(record.Transform, out var s) && s == record)
                _staticByTransform.Remove(record.Transform);
            _pending.Remove(record);
            if (record.Created)
            {
                _destroy.Add(record.Handle);
                _byHandle.Remove(record.Handle.id);
                RemoveSlot(record);
                record.Handle = default;
            }
        }

        // ---- joints --------------------------------------------------------------------

        internal static void Attach(AgesJoint joint)
        {
            var world = For(joint.gameObject, true);
            if (world != null) world.AddJoint(joint);
        }

        internal void AddJoint(AgesJoint joint)
        {
            if (!IsBuilt || joint.World != null) return;
            joint.World = this;
            _joints.Add(joint);
        }

        internal void Detach(AgesJoint joint)
        {
            if (joint.World != this) return;
            if (joint.Handle.id != 0)
            {
                PhysSystem.Handle.Complete();
                Api.joint_destroy(PhysSystem.Context, _world, joint.Handle);
                _jointByHandle.Remove(joint.Handle.id);
            }
            _joints.Remove(joint);
            joint.Detached();
        }

        internal void UpdateJoint(AgesJoint joint)
        {
            if (!IsBuilt || joint.Handle.id == 0) return;
            if (!joint.TryDesc(out var desc)) return;
            PhysSystem.Handle.Complete();
            int r = Api.joint_set(PhysSystem.Context, _world, joint.Handle, &desc);
            if (r < 0) Debug.LogWarning($"[ages:phys] joint_set: {AgesCore.ResultName(r)}", joint);
        }

        internal void QueueTarget(in AgesPhysJointTarget target)
        {
            for (int i = 0; i < _targets.Count; i++)
                if (_targets[i].joint.id == target.joint.id)
                {
                    var t = _targets[i];
                    if ((target.mask & AgesPhysH.AGES_PHYS_TARGET_LINEAR_POSITION) != 0) t.linear_position = target.linear_position;
                    if ((target.mask & AgesPhysH.AGES_PHYS_TARGET_LINEAR_VELOCITY) != 0) t.linear_velocity = target.linear_velocity;
                    if ((target.mask & AgesPhysH.AGES_PHYS_TARGET_ANGULAR_POSITION) != 0) t.angular_position = target.angular_position;
                    if ((target.mask & AgesPhysH.AGES_PHYS_TARGET_ANGULAR_VELOCITY) != 0) t.angular_velocity = target.angular_velocity;
                    t.mask |= target.mask;
                    _targets[i] = t;
                    return;
                }
            _targets.Add(target);
        }

        public bool TryGetJointState(AgesJoint joint, out AgesPhysJointState state)
        {
            state = default;
            if (!IsBuilt || joint.Handle.id == 0) return false;
            var handle = joint.Handle;
            AgesPhysJointState s;
            if (Api.joints_get_state(PhysSystem.Context, _world, &handle, 1, &s) < 0) return false;
            state = s;
            return true;
        }

        // ---- flush -------------------------------------------------------------------

        /// <summary>
        /// Sends queued changes to the library: removals, new bodies and joints, shape
        /// rebuilds and commands. Runs before every step and query; cheap when idle.
        /// </summary>
        public void Flush()
        {
            if (!IsBuilt) return;
            if (_destroy.Count == 0 && _pending.Count == 0 && _dirty.Count == 0 && _commands.Count == 0 && _targets.Count == 0 &&
                !HasPendingJoint())
                return;
            PhysSystem.Handle.Complete();
            if (_destroy.Count > 0)
            {
                var handles = _destroy.ToArray();
                fixed (AgesPhysBody* p = handles) Api.bodies_destroy(PhysSystem.Context, _world, p, (uint)handles.Length);
                _destroy.Clear();
                // Joints attached to a destroyed body are gone with it.
                foreach (var j in _joints)
                    if (j != null && j.Handle.id != 0 && !j.BodiesAlive())
                    {
                        _jointByHandle.Remove(j.Handle.id);
                        j.Handle = default;
                    }
            }
            for (int i = 0; i < _pending.Count; i++) Create(_pending[i]);
            _pending.Clear();
            for (int i = 0; i < _dirty.Count; i++) Rebuild(_dirty[i]);
            _dirty.Clear();
            CreateJoints();
            ApplyCommands();
            if (_targets.Count > 0)
            {
                var targets = _targets.ToArray();
                fixed (AgesPhysJointTarget* p = targets) Api.joints_set_targets(PhysSystem.Context, _world, p, (uint)targets.Length);
                _targets.Clear();
            }
        }

        bool HasPendingJoint()
        {
            foreach (var j in _joints)
                if (j != null && j.Handle.id == 0 && !j.Failed) return true;
            return false;
        }

        void BuildShapes(PhysBody record, out Vector3 position, out Quaternion rotation)
        {
            record.Transform.GetPositionAndRotation(out position, out rotation);
            _builder.Begin(position, rotation, record.Dynamic, Settings);
            foreach (var s in record.Sources) _builder.Append(s);
        }

        void Create(PhysBody record)
        {
            if (record.Removed || record.Transform == null) return;
            record.Pending = false;
            record.Dirty = false;
            BuildShapes(record, out var position, out var rotation);
            var body = record.Body;
            var desc = new AgesPhysBodyDesc
            {
                size = (uint)sizeof(AgesPhysBodyDesc),
                version = AgesPhysH.AGES_PHYS_BODY_DESC_VERSION,
                type = record.Type,
                transform = AgesConvert.ToAges(position, rotation),
                user = s_NextUser++,
            };
            if (body != null)
            {
                desc.flags = body.Flags();
                desc.linear_velocity = body.initialVelocity.ToAges();
                desc.angular_velocity = body.initialAngularVelocity.ToAges();
                desc.mass = body.mass;
                desc.linear_damping = body.linearDamping;
                desc.angular_damping = body.angularDamping;
                desc.center_of_mass = body.centerOfMass.ToAges();
                desc.max_linear_speed = body.maxLinearSpeed;
                desc.max_angular_speed = body.maxAngularSpeed;
                desc.collision_group = body.collisionGroup;
            }
            AgesPhysBody handle = default;
            var d = &desc;
            var world = _world;
            var h = &handle;
            int r = _builder.WithShapes((shapes, count) =>
            {
                d->shapes = shapes;
                d->shape_count = count;
                return Api.bodies_create(PhysSystem.Context, world, d, 1, h);
            });
            if (r < 0)
            {
                Debug.LogError($"[ages:phys] could not create the body '{record.Transform.name}': {AgesCore.ResultName(r)}. " +
                               "Mesh and terrain shapes need a static or kinematic body.", record.Transform);
                return;
            }
            record.Handle = handle;
            record.ShapeOwners = _builder.Owners.ToArray();
            _byHandle[handle.id] = record;
            AddSlot(record, new Pose(position, rotation));
        }

        void Rebuild(PhysBody record)
        {
            record.Dirty = false;
            if (record.Removed || !record.Created || record.Transform == null) return;
            BuildShapes(record, out _, out _);
            var world = _world;
            var handle = record.Handle;
            int r = _builder.WithShapes((shapes, count) => Api.body_set_shapes(PhysSystem.Context, world, handle, shapes, count));
            if (r < 0)
                Debug.LogError($"[ages:phys] could not set the shapes of '{record.Transform.name}': {AgesCore.ResultName(r)}", record.Transform);
            else
                record.ShapeOwners = _builder.Owners.ToArray();
        }

        void CreateJoints()
        {
            for (int i = 0; i < _joints.Count; i++)
            {
                var j = _joints[i];
                if (j == null || j.Handle.id != 0 || j.Failed || !j.TryDesc(out var desc)) continue;
                AgesPhysJoint handle;
                int r = Api.joint_create(PhysSystem.Context, _world, &desc, &handle);
                if (r < 0)
                {
                    j.Failed = true;
                    Debug.LogError($"[ages:phys] could not create the joint on '{j.name}': {AgesCore.ResultName(r)}", j);
                    continue;
                }
                j.Handle = handle;
                _jointByHandle[handle.id] = j;
            }
        }

        // ---- commands ------------------------------------------------------------------

        internal void Enqueue(PhysBody record, AgesPhysBodyCmd cmd)
        {
            if (record.Removed) return;
            _commands.Add((record, cmd));
        }

        void ApplyCommands()
        {
            if (_commands.Count == 0) return;
            var cmds = new NativeArray<AgesPhysBodyCmd>(_commands.Count, Allocator.Temp);
            int n = 0;
            foreach (var (body, cmd) in _commands)
            {
                if (body.Removed || !body.Created) continue;
                var c = cmd;
                c.body = body.Handle;
                cmds[n++] = c;
            }
            _commands.Clear();
            if (n > 0)
            {
                int r = Api.bodies_apply(PhysSystem.Context, _world, (AgesPhysBodyCmd*)cmds.GetUnsafePtr(), (uint)n);
                if (r < 0) Debug.LogWarning($"[ages:phys] bodies_apply: {AgesCore.ResultName(r)}", this);
            }
            cmds.Dispose();
        }

        internal void Teleported(PhysBody record, Vector3 position, Quaternion rotation)
        {
            if (record.Slot >= 0)
            {
                var pose = new Pose(position, rotation);
                _previous[record.Slot] = _current[record.Slot] = _written[record.Slot] = pose;
            }
            Enqueue(record, new AgesPhysBodyCmd
            {
                kind = AgesPhysH.AGES_PHYS_CMD_SET_TRANSFORM, p = position.ToAges(), q = rotation.normalized.ToAges(),
            });
        }

        // ---- pose arrays ------------------------------------------------------------------

        byte SlotFlagsFor(PhysBody record)
        {
            int mode = record.Body != null && record.Dynamic ? (int)record.Body.interpolation : 0;
            if (mode != 0) _anyInterpolated = true;
            // Static geometry and mirrors are driven from outside: never write their transforms.
            int noWrite = record.Body == null ? SlotNoWrite : 0;
            return (byte)((record.Depth > 0 && record.Body != null ? SlotNested : 0) | (mode << SlotModeShift) | noWrite);
        }

        void AddSlot(PhysBody record, Pose pose)
        {
            record.Slot = _bodies.Count;
            _bodies.Add(record);
            _transforms.Add(record.Transform);
            _previous.Add(pose);
            _current.Add(pose);
            _written.Add(pose);
            _slotFlags.Add(SlotFlagsFor(record));
            _changed.Add(0);
            _found.Add(pose);
            if (record.Depth > 0 && record.Body != null)
            {
                _nested.Add(record);
                _nested.Sort((a, b) => a.Depth.CompareTo(b.Depth));
            }
        }

        void RemoveSlot(PhysBody record)
        {
            int i = record.Slot;
            if (i < 0) return;
            int last = _bodies.Count - 1;
            _bodies[i] = _bodies[last];
            _bodies[i].Slot = i;
            _bodies.RemoveAt(last);
            _transforms.RemoveAtSwapBack(i);
            _previous.RemoveAtSwapBack(i);
            _current.RemoveAtSwapBack(i);
            _written.RemoveAtSwapBack(i);
            _slotFlags.RemoveAtSwapBack(i);
            _changed.RemoveAtSwapBack(i);
            _found.RemoveAtSwapBack(i);
            record.Slot = -1;
            _nested.Remove(record);
            _lastMoved.Clear();
        }

        internal void UpdateInterpolation(PhysBody record)
        {
            if (record.Slot >= 0) _slotFlags[record.Slot] = SlotFlagsFor(record);
        }

        // ---- step -------------------------------------------------------------------------

        /// <summary>One simulation step of `dt` seconds. FixedUpdate does this when Auto Simulate is on.</summary>
        public void Simulate(float dt)
        {
            if (!IsBuilt) Build();
            if (dt <= 0) return;
            SyncTransforms();
            beforeStep?.Invoke(this, dt);
            Flush();
            ApplyDesc();
            PhysSystem.Handle.Complete();
            var step = new AgesPhysStepDesc
            {
                size = (uint)sizeof(AgesPhysStepDesc),
                version = AgesPhysH.AGES_PHYS_STEP_DESC_VERSION,
                dt = dt,
                substeps = (uint)substeps,
            };
            var watch = System.Diagnostics.Stopwatch.StartNew();
            using (s_StepMarker.Auto())
                AgesCore.Check(Api.world_step(PhysSystem.Context, _world, &step), "world_step");
            LastStepMilliseconds = watch.Elapsed.TotalMilliseconds;
            StepCount++;
            ReadMoved();
            Write(1f, !Application.isPlaying);
            DispatchEvents();
            afterStep?.Invoke(this, dt);
        }

        /// <summary>Teleports (or targets) bodies whose transform a script or the user moved.</summary>
        void SyncTransforms()
        {
            if (_bodies.Count == 0) return;
            using var scope = s_SyncMarker.Auto();
            new SyncJob
            {
                written = _written.AsArray(),
                changed = _changed.AsArray(),
                found = _found.AsArray(),
            }.ScheduleReadOnly(_transforms, 64).Complete();
            for (int i = 0; i < _bodies.Count; i++)
            {
                if (_changed[i] == 0) continue;
                var record = _bodies[i];
                var pose = _found[i];
                _previous[i] = _current[i] = _written[i] = pose;
                Enqueue(record, new AgesPhysBodyCmd
                {
                    kind = record.Type == AgesPhysH.AGES_PHYS_BODY_KINEMATIC
                        ? AgesPhysH.AGES_PHYS_CMD_SET_KINEMATIC_TARGET : AgesPhysH.AGES_PHYS_CMD_SET_TRANSFORM,
                    p = pose.position.ToAges(),
                    q = pose.rotation.normalized.ToAges(),
                });
            }
        }

        void ReadMoved()
        {
            // Bodies that moved last step but not this one must stop interpolating.
            foreach (int i in _lastMoved)
                if (i < _bodies.Count) _previous[i] = _current[i];
            _lastMoved.Clear();
            int capacity = Math.Max(_bodies.Count, 16);
            AgesCore.Reserve(ref _movedBodies, capacity);
            AgesCore.Reserve(ref _movedPoses, capacity);
            uint count;
            int r = Api.world_get_moved(PhysSystem.Context, _world, (AgesPhysBody*)_movedBodies.GetUnsafePtr(),
                                        (AgesTransform*)_movedPoses.GetUnsafePtr(), (uint)_movedBodies.Length, &count);
            // Other systems (destruction) create bodies natively, so there can be more than the components.
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                AgesCore.Reserve(ref _movedBodies, (int)count);
                AgesCore.Reserve(ref _movedPoses, (int)count);
                r = Api.world_get_moved(PhysSystem.Context, _world, (AgesPhysBody*)_movedBodies.GetUnsafePtr(),
                                        (AgesTransform*)_movedPoses.GetUnsafePtr(), (uint)_movedBodies.Length, &count);
            }
            AgesCore.Check(r, "world_get_moved");
            for (int n = 0; n < count; n++)
            {
                if (!_byHandle.TryGetValue(_movedBodies[n].id, out var record)) continue;
                int i = record.Slot;
                var t = _movedPoses[n];
                _previous[i] = _current[i];
                _current[i] = new Pose(t.pos.ToUnity(), t.rot.ToUnity());
                _slotFlags[i] = (byte)(_slotFlags[i] | SlotDirty);
                _lastMoved.Add(i);
            }
        }

        void Write(float alpha, bool forceCurrent)
        {
            if (_bodies.Count == 0) return;
            using var scope = s_WriteMarker.Auto();
            new WriteJob
            {
                alpha = alpha,
                forceCurrent = forceCurrent,
                previous = _previous.AsArray(),
                current = _current.AsArray(),
                written = _written.AsArray(),
                flags = _slotFlags.AsArray(),
            }.Schedule(_transforms).Complete();
            // A body under another body moves with its parent: place those afterwards, parents first.
            foreach (var record in _nested)
            {
                int i = record.Slot;
                var pose = Blend(_previous[i], _current[i], (_slotFlags[i] >> SlotModeShift) & 3, alpha, forceCurrent);
                record.Transform.SetPositionAndRotation(pose.position, pose.rotation);
                record.Transform.GetPositionAndRotation(out var p, out var q);
                _written[i] = new Pose(p, q);
                _slotFlags[i] = (byte)(_slotFlags[i] & ~SlotDirty);
            }
        }

        /// <summary>Per rendered frame: moves interpolated and extrapolated bodies between fixed steps.</summary>
        internal void Interpolate(float alpha)
        {
            if (IsBuilt && _anyInterpolated) Write(alpha, false);
        }

        static Pose Blend(Pose a, Pose b, int mode, float alpha, bool forceCurrent)
        {
            if (mode == 0 || forceCurrent) return b;
            float t = mode == (int)AgesInterpolation.Interpolate ? alpha : 1f + alpha;
            return new Pose(Vector3.LerpUnclamped(a.position, b.position, t), Quaternion.SlerpUnclamped(a.rotation, b.rotation, t));
        }

        [Unity.Burst.BurstCompile]
        struct SyncJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<Pose> written;
            [WriteOnly] public NativeArray<byte> changed;
            [NativeDisableParallelForRestriction] public NativeArray<Pose> found;

            public void Execute(int i, TransformAccess t)
            {
                changed[i] = 0;
                if (!t.isValid) return;
                t.GetPositionAndRotation(out var p, out var q);
                var w = written[i];
                // 10 µm / 0.1°-scale thresholds: reading back a written pose is exact to far less.
                if ((p - w.position).sqrMagnitude > 1e-10f || Mathf.Abs(Quaternion.Dot(q, w.rotation)) < 0.999999f)
                {
                    changed[i] = 1;
                    found[i] = new Pose(p, q);
                }
            }
        }

        [Unity.Burst.BurstCompile]
        struct WriteJob : IJobParallelForTransform
        {
            public float alpha;
            public bool forceCurrent;
            [ReadOnly] public NativeArray<Pose> previous;
            [ReadOnly] public NativeArray<Pose> current;
            [NativeDisableParallelForRestriction] public NativeArray<Pose> written;
            [NativeDisableParallelForRestriction] public NativeArray<byte> flags;

            public void Execute(int i, TransformAccess t)
            {
                byte f = flags[i];
                if ((f & (SlotNested | SlotNoWrite)) != 0 || !t.isValid) return;
                int mode = (f >> SlotModeShift) & 3;
                var a = previous[i];
                var b = current[i];
                bool moving = mode != 0 && !forceCurrent && (a.position != b.position || a.rotation != b.rotation);
                if ((f & SlotDirty) == 0 && !moving) return;
                var pose = Blend(a, b, mode, alpha, forceCurrent);
                t.SetPositionAndRotation(pose.position, pose.rotation);
                t.GetPositionAndRotation(out var p, out var q);
                written[i] = new Pose(p, q);
                if (!moving) flags[i] = (byte)(f & ~SlotDirty);
            }
        }

        // ---- events ----------------------------------------------------------------------

        void DispatchEvents()
        {
            while (true)
            {
                uint count, remaining;
                AgesCore.Check(Api.events_drain(PhysSystem.Context, _world, (AgesPhysEvent*)_events.GetUnsafePtr(), (uint)_events.Length,
                                                &count, &remaining), "events_drain");
                for (int i = 0; i < count; i++) Dispatch(_events[i]);
                if (remaining == 0 || count == 0 || !IsBuilt) return;
            }
        }

        void Dispatch(in AgesPhysEvent e)
        {
            switch (e.kind)
            {
                case AgesPhysH.AGES_PHYS_EVENT_CONTACT_BEGIN:
                case AgesPhysH.AGES_PHYS_EVENT_CONTACT_END:
                case AgesPhysH.AGES_PHYS_EVENT_PROBE_BEGIN:
                case AgesPhysH.AGES_PHYS_EVENT_PROBE_END:
                    _byHandle.TryGetValue(e.body0.id, out var a);
                    _byHandle.TryGetValue(e.body1.id, out var b);
                    Notify(e, a, e.shape0, b, e.shape1, -e.normal.ToUnity());
                    Notify(e, b, e.shape1, a, e.shape0, e.normal.ToUnity());
                    break;
                case AgesPhysH.AGES_PHYS_EVENT_JOINT_BROKEN:
                    if (_jointByHandle.TryGetValue(e.joint.id, out var broken) && broken != null) broken.RaiseBroken();
                    break;
            }
            onEvent?.Invoke(e);
        }

        void Notify(in AgesPhysEvent e, PhysBody self, uint shape, PhysBody other, uint otherShape, Vector3 normal)
        {
            if (self?.Body == null || !self.Body.WantsContacts) return;
            var contact = new AgesContact
            {
                collider = self.ShapeOwner(shape) as AgesCollider,
                other = other?.ShapeOwner(otherShape),
                otherBody = other?.Body,
                point = e.position.ToUnity(),
                normal = normal,
                impulse = e.impulse,
            };
            contact.otherCollider = contact.other as AgesCollider;
            try
            {
                switch (e.kind)
                {
                    case AgesPhysH.AGES_PHYS_EVENT_CONTACT_BEGIN: self.Body.RaiseContactBegin(contact); break;
                    case AgesPhysH.AGES_PHYS_EVENT_CONTACT_END: self.Body.RaiseContactEnd(contact); break;
                    case AgesPhysH.AGES_PHYS_EVENT_PROBE_BEGIN: self.Body.RaiseProbeEnter(contact); break;
                    default: self.Body.RaiseProbeExit(contact); break;
                }
            }
            catch (Exception ex) { Debug.LogException(ex, self.Body); }
        }

        // ---- readback --------------------------------------------------------------------

        internal PhysBody Resolve(AgesPhysBody handle) => _byHandle.TryGetValue(handle.id, out var r) ? r : null;

        internal bool TryGetState(PhysBody record, out AgesPhysBodyState state)
        {
            state = default;
            if (!IsBuilt || !record.Created) return false;
            var handle = record.Handle;
            AgesPhysBodyState s;
            if (Api.bodies_get_state(PhysSystem.Context, _world, &handle, 1, &s) < 0) return false;
            state = s;
            return true;
        }

        internal bool TryGetInfo(PhysBody record, out AgesPhysBodyInfo info)
        {
            info = default;
            if (!IsBuilt || !record.Created) return false;
            var i = new AgesPhysBodyInfo { size = (uint)sizeof(AgesPhysBodyInfo), version = AgesPhysH.AGES_PHYS_BODY_INFO_VERSION };
            if (Api.body_info(PhysSystem.Context, _world, record.Handle, &i) < 0) return false;
            info = i;
            return true;
        }

        /// <summary>The component (AgesBody, else the first collider) behind a native body handle.</summary>
        public Component Find(AgesPhysBody handle)
        {
            var r = Resolve(handle);
            if (r == null) return null;
            return r.Body != null ? r.Body : r.ShapeOwner(0);
        }

        public AgesPhysStats Stats()
        {
            var s = new AgesPhysStats { size = (uint)sizeof(AgesPhysStats), version = AgesPhysH.AGES_PHYS_STATS_VERSION };
            if (IsBuilt) AgesCore.Check(Api.world_stats(PhysSystem.Context, _world, &s), "world_stats");
            return s;
        }

        AgesPhysContact[] _stepContacts = Array.Empty<AgesPhysContact>();
        int _stepContactCount;
        long _stepContactsAt = -1;

        /// <summary>
        /// The last step's contacts, read once per step and shared by every caller
        /// without allocating. Valid until the next step.
        /// </summary>
        public ReadOnlySpan<AgesPhysContact> StepContacts()
        {
            if (!IsBuilt) return ReadOnlySpan<AgesPhysContact>.Empty;
            if (_stepContactsAt == StepCount) return new ReadOnlySpan<AgesPhysContact>(_stepContacts, 0, _stepContactCount);
            uint count = 0;
            int r = Api.contacts_get(PhysSystem.Context, _world, null, 0, &count);
            if (r < 0 && r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "contacts_get");
            if (_stepContacts.Length < count) _stepContacts = new AgesPhysContact[Mathf.NextPowerOfTwo((int)count)];
            if (count > 0)
                fixed (AgesPhysContact* p = _stepContacts) AgesCore.Check(Api.contacts_get(PhysSystem.Context, _world, p, count, &count), "contacts_get");
            _stepContactCount = (int)count;
            _stepContactsAt = StepCount;
            return new ReadOnlySpan<AgesPhysContact>(_stepContacts, 0, _stepContactCount);
        }

        public AgesPhysContact[] Contacts()
        {
            if (!IsBuilt) return Array.Empty<AgesPhysContact>();
            uint count = 0;
            int r = Api.contacts_get(PhysSystem.Context, _world, null, 0, &count);
            if (r < 0 && r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "contacts_get");
            var result = new AgesPhysContact[count];
            if (count == 0) return result;
            fixed (AgesPhysContact* p = result) AgesCore.Check(Api.contacts_get(PhysSystem.Context, _world, p, count, &count), "contacts_get");
            return result;
        }

        /// <summary>Joint frames in world space, as the library last solved them (debug drawing).</summary>
        public AgesPhysDebugJoint[] DebugJoints()
        {
            if (!IsBuilt || _jointByHandle.Count == 0) return Array.Empty<AgesPhysDebugJoint>();
            var result = new AgesPhysDebugJoint[_jointByHandle.Count];
            fixed (AgesPhysDebugJoint* p = result)
            {
                var request = new AgesPhysDebugRequest
                {
                    size = (uint)sizeof(AgesPhysDebugRequest),
                    version = AgesPhysH.AGES_PHYS_DEBUG_REQUEST_VERSION,
                    joints = new AgesView { data = p, count = (ulong)result.Length, stride = (uint)sizeof(AgesPhysDebugJoint) },
                };
                AgesCore.Check(Api.debug_snapshot(PhysSystem.Context, _world, &request), "debug_snapshot");
                if (request.joint_count < (ulong)result.Length) Array.Resize(ref result, (int)request.joint_count);
            }
            return result;
        }

        /// <summary>The bodies that have an AgesBody component (not static geometry or natively made ones).</summary>
        public void ComponentBodies(List<AgesPhysBody> into)
        {
            into.Clear();
            foreach (var record in _bodies)
                if (record != null && record.Body != null && record.Handle.id != 0) into.Add(record.Handle);
        }

        /// <summary>Bodies in slot order with their components (debug windows).</summary>
        internal IReadOnlyList<PhysBody> Records => _bodies;

        /// <summary>Floating origin: every position in the world minus `offset`. Move the transforms yourself in the same frame.</summary>
        public void ShiftOrigin(Vector3 offset)
        {
            if (!IsBuilt) return;
            Flush();
            PhysSystem.Handle.Complete();
            var o = offset.ToAges();
            AgesCore.Check(Api.world_shift_origin(PhysSystem.Context, _world, &o), "world_shift_origin");
            for (int i = 0; i < _bodies.Count; i++)
            {
                _previous[i] = new Pose(_previous[i].position - offset, _previous[i].rotation);
                _current[i] = new Pose(_current[i].position - offset, _current[i].rotation);
                _written[i] = new Pose(_written[i].position - offset, _written[i].rotation);
            }
        }

        // ---- character query provider ------------------------------------------------

        /// <summary>
        /// The RANGE-safe query function for in-library character movement, as {user,
        /// fn}. Detach it from consumers when ProviderInvalidated fires.
        /// </summary>
        public (IntPtr user, IntPtr fn) GetCharacterQueryProvider(uint flags = AgesPhysH.AGES_PHYS_CQ_IGNORE_SELF | AgesPhysH.AGES_PHYS_CQ_MOVING_BASES)
        {
            if (!IsBuilt) Build();
            PhysSystem.Handle.Complete();
            var config = new AgesPhysCharQueryConfig
            {
                size = (uint)sizeof(AgesPhysCharQueryConfig),
                version = AgesPhysH.AGES_PHYS_CHAR_QUERY_CONFIG_VERSION,
                world = _world,
                flags = flags,
            };
            AgesPhysCharProvider provider;
            AgesCore.Check(Api.char_query_provider(PhysSystem.Context, _world, &config, &provider), "char_query_provider");
            _providerFlags = flags;
            _providerWanted = true;
            return ((IntPtr)provider.user, (IntPtr)provider.query);
        }

        void OnProviderInvalidated()
        {
            if (_providerWanted) ProviderInvalidated?.Invoke(this);
        }

        void OnSwapped()
        {
            if (!_providerWanted) return;
            GetCharacterQueryProvider(_providerFlags);
            ProviderInvalidated?.Invoke(this);
        }
    }
}
