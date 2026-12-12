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
        /// <summary>Teleports a body (a synced pose from the host) and sets its velocity.</summary>
        void SetTransform(ulong body, AgesTransform transform, AgesVec3 linear, AgesVec3 angular);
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

    /// <summary>
    /// Destruction bodies as AGES Physics bodies, one convex shape per member piece.
    /// With <see cref="mergeFrozen"/>, debris the library freezes (static, by the
    /// budget) is packed into shared static bodies of up to 256 shapes at the end of
    /// the step, so a settled pile costs a few bodies instead of one per piece. A
    /// merged piece that is hit still reports its contacts, and it comes back as its
    /// own body when the library moves, reshapes or removes it.
    /// </summary>
    public sealed unsafe class PhysBridge : IDestructPhysics
    {
        /// <summary>Pack frozen (static) debris into shared static bodies.</summary>
        public bool mergeFrozen;

        // A frozen destruction body inside a merge group: its shapes in world space.
        sealed class Merged
        {
            public ulong body;
            public MergeGroup group;
            public AgesPhysShapeDesc[] shapes;
            public AgesTransform transform;
        }

        sealed class MergeGroup
        {
            public AgesPhysBody phys;
            public readonly List<Merged> members = new List<Merged>();
            public int shapeCount;
            public bool dirty;
        }

        // What made a body, to make it again after a merge.
        struct Made
        {
            public AgesDestructBodyShape[] shapes;
            public DestructCollectionAsset collection;
            public float mass;
        }

        readonly Dictionary<ulong, Made> _made = new Dictionary<ulong, Made>();
        readonly Dictionary<ulong, Merged> _merged = new Dictionary<ulong, Merged>();
        readonly Dictionary<ulong, MergeGroup> _groupOfPhys = new Dictionary<ulong, MergeGroup>();
        readonly List<MergeGroup> _groups = new List<MergeGroup>();
        readonly List<ulong> _pendingMerge = new List<ulong>();
        readonly List<AgesPhysShapeDesc> _scratch = new List<AgesPhysShapeDesc>();

        /// <summary>Frozen destruction bodies now packed into shared static bodies.</summary>
        public int MergedBodies => _merged.Count;
        /// <summary>True while the body is packed into a shared static body.</summary>
        public bool IsMerged(ulong body) => _merged.ContainsKey(body);
        /// <summary>Shapes the body has, merged or not (0 if unknown).</summary>
        public int ShapeCount(ulong body) =>
            _merged.TryGetValue(body, out var m) ? m.shapes.Length : _shapeCounts.TryGetValue(body, out uint n) ? (int)n : 0;
        /// <summary>Shared static bodies holding them.</summary>
        public int MergeGroups => _groupOfPhys.Count;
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
                    geometry_id = (shapes[i].flags & AgesDestructH.AGES_DESTRUCT_SHAPE_PART_HULL) != 0
                        ? collection.HullId((int)shapes[i].node, (int)((shapes[i].flags >> (int)AgesDestructH.AGES_DESTRUCT_SHAPE_PART_SHIFT) & 0xFF))
                        : collection.HullId((int)shapes[i].node),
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
            _made[op.body.id] = new Made { shapes = shapes, collection = collection, mass = op.mass };
        }

        public void SetShapes(in AgesDestructOp op, AgesDestructBodyShape[] shapes, DestructCollectionAsset collection)
        {
            if (_merged.ContainsKey(op.body.id))
            {
                // Out of its group, reshaped, and merged again at the end of the step.
                Unmerge(op.body.id, AgesPhysH.AGES_PHYS_BODY_STATIC);
                _pendingMerge.Add(op.body.id);
            }
            if (!_toPhys.TryGetValue(op.body.id, out var body)) return;
            _made[op.body.id] = new Made { shapes = shapes, collection = collection, mass = op.mass };
            var descs = Shapes(op.body.id, shapes, collection);
            _shapeCounts[op.body.id] = (uint)descs.Length;
            fixed (AgesPhysShapeDesc* p = descs)
                AgesCore.Check(Api.body_set_shapes(PhysSystem.Context, _world.Handle, body, p, (uint)descs.Length), "body_set_shapes");
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_MASS, f = op.mass });
        }

        public void DestroyBody(ulong id)
        {
            _made.Remove(id);
            if (_merged.TryGetValue(id, out var merged))
            {
                _merged.Remove(id);
                merged.group.members.Remove(merged);
                merged.group.shapeCount -= merged.shapes.Length;
                merged.group.dirty = true;
                RebuildGroups();
                return;
            }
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
            if (_merged.ContainsKey(id))
            {
                if (type != AgesPhysH.AGES_PHYS_BODY_STATIC) Unmerge(id, type);
                return;
            }
            if (_toPhys.TryGetValue(id, out var body))
                Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_TYPE, i = type });
            if (type != AgesPhysH.AGES_PHYS_BODY_STATIC) _pendingMerge.Remove(id); // moving again
            else if (mergeFrozen) _pendingMerge.Add(id);
        }

        /// <summary>
        /// Packs the bodies frozen this step into shared static bodies. Call at the end
        /// of the destruction step (AgesDestructionWorld does).
        /// </summary>
        public void Commit()
        {
            if (_pendingMerge.Count == 0) return;
            foreach (ulong id in _pendingMerge)
            {
                if (_merged.ContainsKey(id) || !_toPhys.TryGetValue(id, out var body) || !_made.TryGetValue(id, out var made)) continue;
                AgesPhysBodyState state;
                AgesCore.Check(Api.bodies_get_state(PhysSystem.Context, _world.Handle, &body, 1, &state), "bodies_get_state");
                var local = Shapes(id, made.shapes, made.collection);
                var t = state.transform;
                var rot = t.rot.ToUnity();
                var pos = t.pos.ToUnity();
                for (int i = 0; i < local.Length; i++)
                {
                    var l = local[i].local;
                    local[i].local.pos = (pos + rot * l.pos.ToUnity()).ToAges();
                    local[i].local.rot = (rot * l.rot.ToUnity()).normalized.ToAges();
                }
                var group = _groups.Find(g => g.shapeCount + local.Length <= (int)AgesPhysH.AGES_PHYS_MAX_SHAPES_PER_BODY);
                if (group == null) _groups.Add(group = new MergeGroup());
                var m = new Merged { body = id, group = group, shapes = local, transform = t };
                group.members.Add(m);
                group.shapeCount += local.Length;
                group.dirty = true;
                _merged[id] = m;
                // Its own body goes.
                if (_world != null && _world.IsBuilt)
                    AgesCore.Check(Api.bodies_destroy(PhysSystem.Context, _world.Handle, &body, 1), "bodies_destroy");
                _toPhys.Remove(id);
                _shapeCounts.Remove(id);
                _toDestruct.Remove(body.id);
            }
            _pendingMerge.Clear();
            RebuildGroups();
        }

        // Out of its group and back as its own body of `type`.
        void Unmerge(ulong id, int type)
        {
            if (!_merged.TryGetValue(id, out var m)) return;
            _merged.Remove(id);
            m.group.members.Remove(m);
            m.group.shapeCount -= m.shapes.Length;
            m.group.dirty = true;
            RebuildGroups();
            if (!_made.TryGetValue(id, out var made)) return;
            var op = new AgesDestructOp
            {
                body = new AgesDestructBody { id = id },
                type = type,
                transform = m.transform,
                mass = made.mass,
            };
            CreateBody(op, made.shapes, made.collection);
        }

        void RebuildGroups()
        {
            if (_world == null || !_world.IsBuilt) return;
            for (int g = _groups.Count - 1; g >= 0; g--)
            {
                var group = _groups[g];
                if (!group.dirty) continue;
                group.dirty = false;
                if (group.members.Count == 0)
                {
                    if (group.phys.id != 0)
                    {
                        var phys = group.phys;
                        AgesCore.Check(Api.bodies_destroy(PhysSystem.Context, _world.Handle, &phys, 1), "bodies_destroy");
                        _groupOfPhys.Remove(phys.id);
                    }
                    _groups.RemoveAt(g);
                    continue;
                }
                _scratch.Clear();
                foreach (var m in group.members) _scratch.AddRange(m.shapes);
                var descs = _scratch.ToArray();
                fixed (AgesPhysShapeDesc* p = descs)
                {
                    if (group.phys.id == 0)
                    {
                        var desc = new AgesPhysBodyDesc
                        {
                            size = (uint)sizeof(AgesPhysBodyDesc),
                            version = AgesPhysH.AGES_PHYS_BODY_DESC_VERSION,
                            type = AgesPhysH.AGES_PHYS_BODY_STATIC,
                            transform = new AgesTransform
                            {
                                rot = new AgesQuat { w = 1 },
                                scale = new AgesVec3 { x = 1, y = 1, z = 1 },
                            },
                            shape_count = (uint)descs.Length,
                            shapes = p,
                        };
                        AgesPhysBody created;
                        AgesCore.Check(Api.bodies_create(PhysSystem.Context, _world.Handle, &desc, 1, &created), "bodies_create");
                        group.phys = created;
                        _groupOfPhys[created.id] = group;
                    }
                    else
                    {
                        AgesCore.Check(Api.body_set_shapes(PhysSystem.Context, _world.Handle, group.phys, p, (uint)descs.Length), "body_set_shapes");
                    }
                }
            }
        }

        public void SetVelocity(ulong id, AgesVec3 linear, AgesVec3 angular)
        {
            if (_merged.ContainsKey(id)) return; // static
            if (!_toPhys.TryGetValue(id, out var body)) return;
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_LINEAR_VELOCITY, v = linear });
            Apply(new AgesPhysBodyCmd { body = body, kind = AgesPhysH.AGES_PHYS_CMD_SET_ANGULAR_VELOCITY, v = angular });
        }

        public void SetTransform(ulong id, AgesTransform transform, AgesVec3 linear, AgesVec3 angular)
        {
            if (_merged.TryGetValue(id, out var m))
            {
                // Out of its group at the new place; merged again at the end of the step.
                m.transform = transform;
                Unmerge(id, AgesPhysH.AGES_PHYS_BODY_STATIC);
                if (mergeFrozen) _pendingMerge.Add(id);
                return;
            }
            if (!_toPhys.TryGetValue(id, out var body)) return;
            Apply(new AgesPhysBodyCmd
            {
                body = body,
                kind = AgesPhysH.AGES_PHYS_CMD_SET_TRANSFORM,
                p = transform.pos,
                q = transform.rot,
            });
            SetVelocity(id, linear, angular);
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
            if (_groupOfPhys.TryGetValue(phys, out var group))
            {
                // A merged piece: the contact goes to its own body and shape.
                foreach (var m in group.members)
                {
                    if (shape < m.shapes.Length)
                    {
                        into.Add(new AgesDestructContact
                        {
                            body = new AgesDestructBody { id = m.body },
                            shape = shape,
                            position = c.position,
                            impulse = c.impulse,
                        });
                        return;
                    }
                    shape -= (uint)m.shapes.Length;
                }
                return;
            }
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
            foreach (var group in _groups)
            {
                group.members.Clear();
                group.dirty = true;
            }
            RebuildGroups();
            _groups.Clear();
            _groupOfPhys.Clear();
            _merged.Clear();
            _made.Clear();
            _pendingMerge.Clear();
        }
    }
}
