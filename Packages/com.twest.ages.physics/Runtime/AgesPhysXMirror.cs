// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// Copies Unity (PhysX) colliders into the AGES world so AGES bodies can land on
    /// level geometry authored for Unity's engine. One way only: PhysX never sees AGES
    /// bodies, and Unity's colliders are not changed. Static colliders become static
    /// AGES bodies; kinematic Rigidbodies can be followed.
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
        [Tooltip("Collision preset for mirrored shapes. Empty: by layer.")] public string preset = "";
        [Tooltip("Material for every mirrored shape. None: converted from each collider's physics material.")]
        public AgesPhysicsMaterial material;

        readonly List<PhysBody> _records = new List<PhysBody>();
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
                if (body != null)
                {
                    if (!followKinematics || !body.isKinematic) continue;
                    if (kinematics.TryGetValue(body, out var existing))
                    {
                        existing.Sources.Add(new Source(this, c));
                        ShapeCount++;
                        continue;
                    }
                    var record = world.AddSource(new Source(this, c), body.transform, AgesPhysH.AGES_PHYS_BODY_KINEMATIC);
                    kinematics[body] = record;
                    _records.Add(record);
                }
                else _records.Add(world.AddSource(new Source(this, c), c.transform, AgesPhysH.AGES_PHYS_BODY_STATIC));
                ShapeCount++;
            }
            world.Flush();
            return ShapeCount;
        }

        bool Wanted(Collider c)
        {
            if (!c.enabled) return false;
            if ((layers.value & (1 << c.gameObject.layer)) == 0) return false;
            if (c.isTrigger && !mirrorTriggers) return false;
            if (!(c is BoxCollider || c is SphereCollider || c is CapsuleCollider || c is MeshCollider || c is TerrainCollider)) return false;
            // An AGES object already has its own shapes.
            return c.GetComponentInParent<AgesBody>() == null && c.GetComponent<AgesCollider>() == null;
        }

        public void Clear()
        {
            var world = World;
            foreach (var r in _records)
                if (r.World == world) world.RemoveBody(r);
            _records.Clear();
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
