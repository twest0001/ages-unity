// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>What a target that decides its own visibility answers.</summary>
    public struct AgesVisibility
    {
        public bool visible;
        public Vector3 seenLocation;
        public float strength; // 0 = 1
    }

    /// <summary>
    /// Makes a GameObject something queries and senses can see: an item, a
    /// querier, a listener's body or a stimulus source. Its colliders (and its
    /// children's) count as the entity in traces and line-of-sight checks.
    /// </summary>
    [AddComponentMenu("AGES/Environment Queries/Query Entity")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/QueryEntity.png")]
    [DisallowMultipleComponent]
    [ExecuteAlways] // the query tester needs the entities in Edit Mode
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesQueryEntity : MonoBehaviour
    {
        [Tooltip("0 to 254. 255 = no team.")] [Range(0, 255)] public int team = 255;
        [Tooltip("What an Entities generator can filter on, as a tag name.")]
        [Ages.EditorKit.AgesTag] public string category;
        [Tooltip("Tags that queries can test on this entity.")]
        [Ages.EditorKit.AgesTag] public List<string> tags = new List<string>();
        [Tooltip("Sight can perceive it.")] public bool sightTarget = true;
        [Tooltip("From the transform to the point line-of-sight checks aim at, in world axes (it does not turn with the object).")] public Vector3 sightOffset = new Vector3(0, 1f, 0);

        /// <summary>Set to decide visibility in code instead of a ray to sightOffset.</summary>
        [Tooltip("Set to decide visibility in code instead of a ray to sightOffset.")]
        public System.Func<Vector3, AgesVisibility> CanBeSeenFrom;

        public ulong Id { get; private set; }
        /// <summary>Bumped on every change; each world re-sends the entity when it differs.</summary>
        internal int Version = 1;
        Rigidbody _body;
        Vector3 _lastPosition, _velocity;
        float _lastTime;

        static readonly List<AgesQueryEntity> s_All = new List<AgesQueryEntity>();
        static readonly Dictionary<ulong, AgesQueryEntity> s_ById = new Dictionary<ulong, AgesQueryEntity>();
        static readonly Dictionary<EntityId, ulong> s_ByCollider = new Dictionary<EntityId, ulong>();

        public static IReadOnlyList<AgesQueryEntity> All => s_All;
        public static AgesQueryEntity Find(ulong id) => s_ById.TryGetValue(id, out var e) ? e : null;
        /// <summary>The entity that owns a collider, 0 = none.</summary>
        public static ulong OwnerOf(EntityId collider) => s_ByCollider.TryGetValue(collider, out var id) ? id : 0ul;

        void OnEnable()
        {
            Id = EntityId.ToULong(gameObject.GetEntityId());
            _body = GetComponent<Rigidbody>();
            _lastPosition = transform.position;
            _lastTime = Time.time;
            Version++;
            s_All.Add(this);
            s_ById[Id] = this;
            RefreshColliders();
        }

        void OnDisable()
        {
            s_All.Remove(this);
            s_ById.Remove(Id);
            foreach (var c in GetComponentsInChildren<Collider>(true)) s_ByCollider.Remove(c.GetEntityId());
        }

        /// <summary>Call after adding colliders at run time.</summary>
        public void RefreshColliders()
        {
            foreach (var c in GetComponentsInChildren<Collider>(true))
            {
                // A child entity owns its own colliders.
                var owner = c.GetComponentInParent<AgesQueryEntity>(true);
                if (owner == this) s_ByCollider[c.GetEntityId()] = Id;
            }
        }

        /// <summary>Call after changing team, tags or flags.</summary>
        public void MarkDirty() => Version++;

        void OnValidate() => Version++;

        internal Vector3 Velocity()
        {
            if (_body != null && !_body.isKinematic) return _body.linearVelocity;
            float dt = Time.time - _lastTime;
            // Several syncs may happen in one frame: keep the last measured value.
            if (dt <= 0f) return _velocity;
            _velocity = (transform.position - _lastPosition) / dt;
            _lastPosition = transform.position;
            _lastTime = Time.time;
            return _velocity;
        }
    }
}
