// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Physics;

namespace Ages.Destruct
{
    /// <summary>
    /// What a physics engine must do for destruction. The library decides what
    /// breaks; the engine behind this moves the bodies.
    /// </summary>
    public interface IDestructPhysics
    {
        void CreateBody(in AgesDestructOp op, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection);
        void SetShapes(in AgesDestructOp op, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection);
        void DestroyBody(ulong body);
        void SetType(ulong body, int type);
        void SetVelocity(ulong body, AgesVec3 linear, AgesVec3 angular);
        void AddImpulse(ulong body, AgesVec3 impulse);
        /// <summary>The state of every body, after the physics step.</summary>
        void ReadStates(List<AgesDestructBodyState> into);
        /// <summary>The last step's contacts on destruction bodies.</summary>
        void ReadContacts(List<AgesDestructContact> into);
        /// <summary>Gives a body that is not a destruction body `keep` of the way back to `velocity`.</summary>
        void RestoreOther(ulong other, AgesVec3 velocity, float keep);
        /// <summary>Records the velocities of the other bodies, at the end of each step, for the next contacts.</summary>
        void RememberOthers();
        void Clear();
    }

    /// <summary>Destruction bodies as AGES Physics bodies, one convex shape per member piece.</summary>
    public sealed unsafe class PhysBridge : IDestructPhysics
    {
        readonly AgesPhysicsWorld _world;
        readonly Dictionary<ulong, AgesPhysBody> _toPhys = new Dictionary<ulong, AgesPhysBody>();
        readonly Dictionary<ulong, ulong> _toDestruct = new Dictionary<ulong, ulong>();
        readonly List<ulong> _ids = new List<ulong>();
        readonly Dictionary<ulong, uint> _shapeCounts = new Dictionary<ulong, uint>();
        readonly Dictionary<ulong, AgesVec3> _before = new Dictionary<ulong, AgesVec3>();
        readonly List<AgesPhysBody> _others = new List<AgesPhysBody>();
        AgesPhysBody[] _bodies = new AgesPhysBody[64];
        AgesPhysBodyState[] _states = new AgesPhysBodyState[64];

        public PhysBridge(AgesPhysicsWorld world) => _world = world;

        static ref AgesPhysApi Api => ref PhysSystem.Api;

        AgesPhysShapeDesc[] Shapes(ulong body, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection)
        {
            var preset = _world.Settings != null ? _world.Settings.Resolve(null, 0, true) : AgesCollisionSettings.BuiltIn(true);
            var filter = preset.ToNative();
            var result = new AgesPhysShapeDesc[System.Math.Min(shapes.Length, (int)AgesPhysH.AGES_PHYS_MAX_SHAPES_PER_BODY)];
            for (int i = 0; i < result.Length; i++)
            {
                result[i] = new AgesPhysShapeDesc
                {
                    local = shapes[i].local,
                    geom = AgesPhysH.AGES_PHYS_GEOM_CONVEX,
                    flags = AgesPhysH.AGES_PHYS_SHAPE_SIM | AgesPhysH.AGES_PHYS_SHAPE_QUERY | AgesPhysH.AGES_PHYS_SHAPE_NOTIFY,
                    geometry_id = collection.HullId((int)shapes[i].node),
                    filter = filter,
                    user = body,
                };
            }
            return result;
        }

        public void CreateBody(in AgesDestructOp op, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection)
        {
            var descs = Shapes(op.body.id, shapes, collection);
            AgesPhysBody created;
            fixed (AgesPhysShapeDesc* p = descs)
            {
                var desc = new AgesPhysBodyDesc
                {
                    size = (uint)sizeof(AgesPhysBodyDesc),
                    version = AgesPhysH.AGES_PHYS_BODY_DESC_VERSION,
                    type = op.type, // destruct and phys use the same values
                    flags = AgesPhysH.AGES_PHYS_BODY_EXPLICIT_MASS |
                            ((op.flags & AgesDestructH.AGES_DESTRUCT_OBJECT_SLEEPING) != 0 ? AgesPhysH.AGES_PHYS_BODY_START_ASLEEP : 0u),
                    transform = op.transform,
                    linear_velocity = op.linear_velocity,
                    angular_velocity = op.angular_velocity,
                    mass = op.mass,
                    sleep_threshold_scale = collection.settings != null ? collection.settings.sleepThresholdScale : 0,
                    shape_count = (uint)descs.Length,
                    shapes = p,
                    user = op.body.id,
                };
                AgesCore.Check(Api.bodies_create(PhysSystem.Context, _world.Handle, &desc, 1, &created), "bodies_create");
            }
            _toPhys[op.body.id] = created;
            _shapeCounts[op.body.id] = (uint)descs.Length;
            _toDestruct[created.id] = op.body.id;
        }

        public void SetShapes(in AgesDestructOp op, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection)
        {
            if (!_toPhys.TryGetValue(op.body.id, out var body)) return;
            var descs = Shapes(op.body.id, shapes, collection);
            _shapeCounts[op.body.id] = (uint)descs.Length;
            fixed (AgesPhysShapeDesc* p = descs)
                AgesCore.Check(Api.body_set_shapes(PhysSystem.Context, _world.Handle, body, p, (uint)descs.Length), "body_set_shapes");
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_MASS, f = op.mass });
        }

        public void DestroyBody(ulong id)
        {
            if (!_toPhys.TryGetValue(id, out var body)) return;
            // On scene unload the physics world can go first, taking its bodies with it.
            if (_world != null && _world.IsBuilt)
                AgesCore.Check(Api.bodies_destroy(PhysSystem.Context, _world.Handle, &body, 1), "bodies_destroy");
            _toPhys.Remove(id);
            _shapeCounts.Remove(id);
            _toDestruct.Remove(body.id);
        }

        public void SetType(ulong id, int type)
        {
            if (_toPhys.TryGetValue(id, out var body))
                Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_TYPE, i = type });
        }

        public void SetVelocity(ulong id, AgesVec3 linear, AgesVec3 angular)
        {
            if (!_toPhys.TryGetValue(id, out var body)) return;
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_LINEAR_VELOCITY, v = linear });
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_ANGULAR_VELOCITY, v = angular });
        }

        public void AddImpulse(ulong id, AgesVec3 impulse)
        {
            if (_toPhys.TryGetValue(id, out var body))
                Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_ADD_IMPULSE, v = impulse });
        }

        void Apply(AgesPhysBodyCmd cmd) =>
            AgesCore.Check(Api.bodies_apply(PhysSystem.Context, _world.Handle, &cmd, 1), "bodies_apply");

        public void ReadStates(List<AgesDestructBodyState> into)
        {
            into.Clear();
            int n = _toPhys.Count;
            if (n == 0) return;
            if (_bodies.Length < n)
            {
                _bodies = new AgesPhysBody[n * 2];
                _states = new AgesPhysBodyState[n * 2];
            }
            _ids.Clear();
            foreach (var kv in _toPhys)
            {
                _bodies[_ids.Count] = kv.Value;
                _ids.Add(kv.Key);
            }
            fixed (AgesPhysBody* b = _bodies)
            fixed (AgesPhysBodyState* s = _states)
                AgesCore.Check(Api.bodies_get_state(PhysSystem.Context, _world.Handle, b, (uint)n, s), "bodies_get_state");
            for (int i = 0; i < n; i++)
            {
                if ((_states[i].flags & AgesPhysH.AGES_PHYS_STATE_DISABLED) != 0) continue;
                into.Add(new AgesDestructBodyState
                {
                    body = new AgesDestructBody { id = _ids[i] },
                    transform = _states[i].transform,
                    linear_velocity = _states[i].linear_velocity,
                    angular_velocity = _states[i].angular_velocity,
                    flags = (_states[i].flags & AgesPhysH.AGES_PHYS_STATE_SLEEPING) != 0 ? AgesDestructH.AGES_DESTRUCT_STATE_SLEEPING : 0u,
                });
            }
        }

        public void ReadContacts(List<AgesDestructContact> into)
        {
            into.Clear();
            foreach (ref readonly var c in _world.StepContacts())
            {
                Add(into, c.body0.id, c.shape0, c.body1.id, c);
                Add(into, c.body1.id, c.shape1, c.body0.id, c);
            }
        }

        public void RememberOthers()
        {
            _before.Clear();
            _world.ComponentBodies(_others);
            foreach (var other in _others)
            {
                var body = other;
                AgesPhysBodyState state;
                if (Api.bodies_get_state(PhysSystem.Context, _world.Handle, &body, 1, &state) == AgesAbiH.AGES_OK)
                    _before[body.id] = state.linear_velocity;
            }
        }

        // The velocity `other` had before the step. False when there is nothing to restore:
        // a destruction body, static geometry, a body that cannot move or a new one.
        bool TryVelocityBefore(ulong other, out AgesVec3 velocity)
        {
            if (!_before.TryGetValue(other, out velocity)) return false;
            var info = new AgesPhysBodyInfo
            {
                size = (uint)sizeof(AgesPhysBodyInfo),
                version = AgesPhysH.AGES_PHYS_BODY_INFO_VERSION,
            };
            return Api.body_info(PhysSystem.Context, _world.Handle, new AgesPhysBody { id = other }, &info) == AgesAbiH.AGES_OK &&
                   info.mass > 0;
        }

        public void RestoreOther(ulong other, AgesVec3 velocity, float keep)
        {
            var body = new AgesPhysBody { id = other };
            AgesPhysBodyState state;
            // The body may have been destroyed since the contact.
            if (Api.bodies_get_state(PhysSystem.Context, _world.Handle, &body, 1, &state) != AgesAbiH.AGES_OK) return;
            var v = state.linear_velocity;
            v.x += (velocity.x - v.x) * keep; // AGES-AXIS-OK: component-wise blend
            v.y += (velocity.y - v.y) * keep; // AGES-AXIS-OK: component-wise blend
            v.z += (velocity.z - v.z) * keep; // AGES-AXIS-OK: component-wise blend
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_LINEAR_VELOCITY, v = v });
        }

        void Add(List<AgesDestructContact> into, ulong phys, uint shape, ulong other, in AgesPhysContact c)
        {
            if (!_toDestruct.TryGetValue(phys, out ulong body)) return;
            // A contact can be older than the last change of the body's shapes.
            if (shape >= _shapeCounts[body]) return;
            AgesVec3 before = default;
            bool restore = _before.Count > 0 && TryVelocityBefore(other, out before);
            into.Add(new AgesDestructContact
            {
                body = new AgesDestructBody { id = body },
                other_user = restore ? other : 0,
                other_velocity = before,
                shape = shape,
                position = c.position,
                impulse = c.impulse,
            });
        }

        public void Clear()
        {
            _ids.Clear();
            _ids.AddRange(_toPhys.Keys);
            foreach (ulong id in _ids) DestroyBody(id);
            _toPhys.Clear();
            _toDestruct.Clear();
        }
    }
}
