// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// Copies Unity (PhysX) colliders into the AGES world so AGES bodies can land on
    /// level geometry authored for Unity's engine. Unity's colliders are not changed.
    /// Static colliders become static AGES bodies; kinematic Rigidbodies are followed.
    /// Dynamic Rigidbodies and CharacterControllers become kinematic AGES proxies that
    /// move where PhysX will move them this step, so they push AGES bodies (debris);
    /// the contact impulses are then given back to the Rigidbodies (and reported for
    /// characters), split by the two masses, so debris pushes back.
    /// </summary>
    [AddComponentMenu("AGES/Physics/AGES PhysX Mirror")]
    [RequireComponent(typeof(AgesPhysicsWorld))]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Mirror.png")]
    public sealed class AgesPhysXMirror : MonoBehaviour
    {
        [Tooltip("Unity layers whose colliders are mirrored.")] public LayerMask layers = ~0;
        [Tooltip("Mirror the colliders as soon as the scene starts.")]
        public bool mirrorOnStart = true;
        [Tooltip("Mirror trigger colliders as AGES probes.")] public bool mirrorTriggers;
        [Tooltip("Follow colliders of kinematic PhysX Rigidbodies as AGES kinematic bodies.")] public bool followKinematics = true;
        [Tooltip("Two-way: dynamic PhysX Rigidbodies push AGES bodies, and AGES bodies push them back.")]
        public bool followDynamics = true;
        [Tooltip("Two-way: CharacterControllers push AGES bodies; the push back is reported in onCharacterImpulse.")]
        public bool followCharacters = true;
        [Min(0.01f), Tooltip("Mass (kg) of a CharacterController when contact impulses are split.")] public float characterMass = 80f;
        [Tooltip("Split each contact impulse by the two masses (heavy debris slows a light prop; light debris barely slows a truck). Off: AGES bodies bounce off as from an immovable body.")]
        public bool massCoupling = true;
        [Min(0), Tooltip("Multiplies the impulses given back to PhysX bodies.")] public float reactionScale = 1f;
        [Tooltip("Collision preset for mirrored shapes. Empty: by layer.")] public string preset = "";
        [Tooltip("Material for every mirrored shape. None: converted from each collider's physics material.")]
        public AgesPhysicsMaterial material;

        readonly List<PhysBody> _records = new List<PhysBody>();
        readonly List<Proxy> _proxies = new List<Proxy>();
        readonly Dictionary<ulong, int> _proxyByHandle = new Dictionary<ulong, int>();
        readonly Dictionary<ulong, float> _massOf = new Dictionary<ulong, float>();
        AgesPhysicsWorld _hooked;

        struct Proxy
        {
            public PhysBody record;
            public Rigidbody body;              // or
            public CharacterController character;
        }

        /// <summary>
        /// An AGES body pushed a CharacterController: the impulse (N·s, world) the
        /// character should take and where. Move the character with it as you see fit.
        /// </summary>
        public event Action<CharacterController, Vector3, Vector3> onCharacterImpulse;

        /// <summary>Total impulse (N·s) given back to PhysX bodies and characters in the last step.</summary>
        public float LastReactionImpulse { get; private set; }
        readonly Dictionary<PhysicsMaterial, AgesPhysicsMaterial> _converted = new Dictionary<PhysicsMaterial, AgesPhysicsMaterial>();

        /// <summary>Number of Unity colliders mirrored.</summary>
        public int ShapeCount { get; private set; }
        public int BodyCount => _records.Count;

        AgesPhysicsWorld World => GetComponent<AgesPhysicsWorld>();

        void Start()
        {
            if (mirrorOnStart && ShapeCount == 0) Mirror();
        }

        void OnDisable() => Clear();

        /// <summary>Mirrors again from the colliders now in the scene. Returns the number mirrored.</summary>
        public int Mirror()
        {
            var world = World;
            if (!world.IsBuilt) world.Build();
            Clear();
            var kinematics = new Dictionary<Rigidbody, PhysBody>();
            foreach (var c in AgesPhysicsWorld.InHierarchyOrder<Collider>(gameObject.scene))
            {
                if (!Wanted(c)) continue;
                var body = c.attachedRigidbody;
                if (c is CharacterController character)
                {
                    var record = world.AddSource(new Source(this, c), character.transform, AgesPhysH.AGES_PHYS_BODY_KINEMATIC);
                    _records.Add(record);
                    _proxies.Add(new Proxy { record = record, character = character });
                }
                else if (body != null)
                {
                    if (body.isKinematic ? !followKinematics : !followDynamics) continue;
                    if (kinematics.TryGetValue(body, out var existing))
                    {
                        existing.Sources.Add(new Source(this, c));
                        ShapeCount++;
                        continue;
                    }
                    var record = world.AddSource(new Source(this, c), body.transform, AgesPhysH.AGES_PHYS_BODY_KINEMATIC);
                    kinematics[body] = record;
                    _records.Add(record);
                    // Bodies that start kinematic and are later let go are followed as dynamic too.
                    if (followDynamics) _proxies.Add(new Proxy { record = record, body = body });
                }
                else _records.Add(world.AddSource(new Source(this, c), c.transform, AgesPhysH.AGES_PHYS_BODY_STATIC));
                ShapeCount++;
            }
            world.Flush();
            if (_proxies.Count > 0)
            {
                _hooked = world;
                world.beforeStep += BeforeStep;
                world.afterStep += AfterStep;
            }
            return ShapeCount;
        }

        // Proxies go where PhysX will put their bodies this step (it steps right after
        // AGES), so AGES sees their real velocity. Runs after AGES synced moved transforms.
        void BeforeStep(AgesPhysicsWorld world, float dt)
        {
            for (int i = 0; i < _proxies.Count; i++)
            {
                var proxy = _proxies[i];
                if (proxy.record.Removed) continue;
                Vector3 position;
                Quaternion rotation;
                if (proxy.body != null)
                {
                    if (proxy.body.isKinematic) continue; // follows its transform
                    position = proxy.body.position + proxy.body.linearVelocity * dt;
                    var w = proxy.body.angularVelocity;
                    float angle = w.magnitude * dt;
                    rotation = angle > 1e-6f ? Quaternion.AngleAxis(angle * Mathf.Rad2Deg, w.normalized) * proxy.body.rotation
                                             : proxy.body.rotation;
                }
                else if (proxy.character != null)
                {
                    var t = proxy.character.transform;
                    position = t.position + proxy.character.velocity * dt;
                    rotation = t.rotation;
                }
                else continue;
                world.Enqueue(proxy.record, new AgesPhysBodyCmd
                {
                    kind = AgesPhysH.AGES_PHYS_CMD_SET_KINEMATIC_TARGET,
                    p = position.ToAges(),
                    q = rotation.normalized.ToAges(),
                });
            }
        }

        // Gives the contact impulses on proxies back to their PhysX bodies.
        unsafe void AfterStep(AgesPhysicsWorld world, float dt)
        {
            LastReactionImpulse = 0;
            if (_proxyByHandle.Count != CreatedProxies())
            {
                _proxyByHandle.Clear();
                for (int i = 0; i < _proxies.Count; i++)
                    if (_proxies[i].record.Created && !_proxies[i].record.Removed) _proxyByHandle[_proxies[i].record.Handle.id] = i;
            }
            if (_proxyByHandle.Count == 0) return;
            _massOf.Clear();
            foreach (ref readonly var c in world.StepContacts())
            {
                if (c.impulse <= 0) continue;
                bool first = _proxyByHandle.TryGetValue(c.body0.id, out int index);
                bool second = _proxyByHandle.TryGetValue(c.body1.id, out int index1);
                if (first == second) continue; // neither, or two proxies
                if (second) index = index1;
                var other = first ? c.body1 : c.body0;
                if (!_massOf.TryGetValue(other.id, out float otherMass))
                {
                    var info = new AgesPhysBodyInfo { size = (uint)sizeof(AgesPhysBodyInfo), version = AgesPhysH.AGES_PHYS_BODY_INFO_VERSION };
                    otherMass = PhysSystem.Api.body_info(PhysSystem.Context, world.Handle, other, &info) == AgesAbiH.AGES_OK ? info.mass : 0;
                    _massOf[other.id] = otherMass;
                }
                if (otherMass <= 0) continue; // static or kinematic: PhysX handles its own
                var proxy = _proxies[index];
                // The impulse pushes body1 along +normal and body0 along -normal.
                var n = new Vector3(c.normal.x, c.normal.y, c.normal.z);
                var onProxy = first ? -n : n;
                float mine = proxy.body != null ? proxy.body.mass : characterMass;
                float share = massCoupling ? mine / (mine + otherMass) : 1f;
                var impulse = onProxy * (c.impulse * share * reactionScale);
                var point = new Vector3(c.position.x, c.position.y, c.position.z);
                if (proxy.body != null)
                {
                    if (proxy.body.isKinematic) continue;
                    proxy.body.AddForceAtPosition(impulse, point, ForceMode.Impulse);
                }
                else if (proxy.character != null) onCharacterImpulse?.Invoke(proxy.character, impulse, point);
                else continue;
                LastReactionImpulse += impulse.magnitude;
                // The AGES body was pushed as by an immovable body: take back the part a
                // body of the proxy's mass would not have given it.
                if (massCoupling && share < 1f)
                {
                    var back = new AgesPhysBodyCmd
                    {
                        body = other,
                        kind = AgesPhysH.AGES_PHYS_CMD_ADD_IMPULSE_AT,
                        v = (onProxy * (c.impulse * (1f - share))).ToAges(),
                        p = c.position,
                    };
                    PhysSystem.Api.bodies_apply(PhysSystem.Context, world.Handle, &back, 1);
                }
            }
        }

        int CreatedProxies()
        {
            int n = 0;
            foreach (var p in _proxies)
                if (p.record.Created && !p.record.Removed) n++;
            return n;
        }

        bool Wanted(Collider c)
        {
            if (!c.enabled) return false;
            if ((layers.value & (1 << c.gameObject.layer)) == 0) return false;
            if (c.isTrigger && !mirrorTriggers) return false;
            if (c.GetComponentInParent<IAgesPhysXMirrorSkip>() != null) return false;
            if (c is CharacterController) return followCharacters && c.GetComponentInParent<AgesBody>() == null;
            if (!(c is BoxCollider || c is SphereCollider || c is CapsuleCollider || c is MeshCollider || c is TerrainCollider)) return false;
            // An AGES object already has its own shapes.
            return c.GetComponentInParent<AgesBody>() == null && c.GetComponent<AgesCollider>() == null;
        }

        public void Clear()
        {
            var world = World;
            if (_hooked != null)
            {
                _hooked.beforeStep -= BeforeStep;
                _hooked.afterStep -= AfterStep;
                _hooked = null;
            }
            foreach (var r in _records)
                if (r.World == world) world.RemoveBody(r);
            _records.Clear();
            _proxies.Clear();
            _proxyByHandle.Clear();
            ShapeCount = 0;
        }

        AgesPhysicsMaterial MaterialFor(Collider c)
        {
            if (material != null) return material;
            var source = c.sharedMaterial;
            if (source == null) return null;
            if (!_converted.TryGetValue(source, out var m))
            {
                m = ScriptableObject.CreateInstance<AgesPhysicsMaterial>();
                m.name = source.name + " (mirrored)";
                m.hideFlags = HideFlags.HideAndDontSave;
                m.friction = source.dynamicFriction;
                m.staticFriction = source.staticFriction;
                m.restitution = source.bounciness;
                _converted[source] = m;
            }
            return m;
        }

        sealed class Source : IShapeSource
        {
            readonly AgesPhysXMirror _mirror;
            readonly Collider _collider;

            public Source(AgesPhysXMirror mirror, Collider collider)
            {
                _mirror = mirror;
                _collider = collider;
            }

            public Component Owner => _collider;

            public void AppendShapes(ShapeBuilder builder)
            {
                if (_collider == null) return;
                var t = _collider.transform;
                var m = _mirror.MaterialFor(_collider);
                var style = new ShapeStyle
                {
                    Filter = builder.Filter(_mirror.preset, _collider.gameObject.layer),
                    Material = m != null ? m.Register() : 0,
                    Flags = (_collider.isTrigger ? AgesPhysH.AGES_PHYS_SHAPE_PROBE : AgesPhysH.AGES_PHYS_SHAPE_SIM) |
                            AgesPhysH.AGES_PHYS_SHAPE_QUERY | AgesPhysH.AGES_PHYS_SHAPE_NOTIFY,
                };
                var scale = t.lossyScale;
                switch (_collider)
                {
                    case BoxCollider box:
                        builder.Box(t.TransformPoint(box.center), t.rotation, Vector3.Scale(box.size, scale).Abs() * 0.5f, style);
                        break;
                    case SphereCollider sphere:
                    {
                        var s = scale.Abs();
                        builder.Sphere(t.TransformPoint(sphere.center), sphere.radius * Mathf.Max(s.x, s.y, s.z), style);
                        break;
                    }
                    case CharacterController character:
                    {
                        var s = scale.Abs();
                        float r = character.radius * Mathf.Max(s.x, s.z);
                        float half = Mathf.Max(0f, character.height * s.y * 0.5f - r);
                        builder.Capsule(t.TransformPoint(character.center), t.rotation, Vector3.up, half, r, style);
                        break;
                    }
                    case CapsuleCollider capsule:
                    {
                        var s = scale.Abs();
                        int d = capsule.direction;
                        float r = capsule.radius * Mathf.Max(s[(d + 1) % 3], s[(d + 2) % 3]);
                        float half = Mathf.Max(0f, capsule.height * s[d] * 0.5f - r);
                        var axis = d == 0 ? Vector3.right : d == 1 ? Vector3.up : Vector3.forward;
                        builder.Capsule(t.TransformPoint(capsule.center), t.rotation, axis, half, r, style);
                        break;
                    }
                    case MeshCollider mesh:
                    {
                        var kind = mesh.convex ? AgesGeometryKind.Convex : AgesGeometryKind.Mesh;
                        ulong id = GeometryCache.Resolve(null, mesh.sharedMesh, kind, -1f, mesh);
                        if (id != 0)
                            builder.Geometry((int)kind, id, t.position, t.rotation, scale, style);
                        break;
                    }
                    case TerrainCollider terrain:
                    {
                        ulong id = GeometryCache.Resolve(null, terrain.terrainData, terrain);
                        if (id != 0)
                            builder.HeightField(id, t.position, style);
                        break;
                    }
                }
            }
        }
    }
}
