// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Move
{
    enum ColliderShape : byte { Other, Box, Mesh }

    /// <summary>What a hit on one collider means to the library. Read by the conversion job.</summary>
    struct ColliderInfo
    {
        public ulong motor;       // character handle id when the collider is a motor's capsule
        public ulong body;        // dynamic body id, 0 = static world
        public uint surface;
        public uint flags;        // AGES_MOVE_HIT_NO_STEP_UP / SLOPE_OVERRIDE
        public float slopeCos;
        public ColliderShape shape;
        public float3 center, axisX, axisY, axisZ, half; // boxes only

        /// <summary>
        /// The normal of the face most against the sweep at a point on this box (an
        /// edge or corner touches more than one face; the sim needs the tread, not
        /// the riser). `contact` is the sweep's contact normal.
        /// </summary>
        public float3 FaceNormal(float3 point, float3 sweepDirection, float3 contact)
        {
            const float Edge = 0.005f;
            float3 d = point - center;
            float3 local = new float3(math.dot(d, axisX), math.dot(d, axisY), math.dot(d, axisZ));
            float best = float.MaxValue;
            float3 normal = contact;
            bool found = false;
            for (int i = 0; i < 3; i++)
            {
                if (math.abs(local[i]) < half[i] - Edge) continue;
                float3 n = (i == 0 ? axisX : i == 1 ? axisY : axisZ) * (local[i] < 0 ? -1f : 1f);
                if (math.dot(n, contact) < -0.01f) continue; // the far side of a thin box
                float against = math.dot(n, sweepDirection);
                if (against >= best) continue;
                best = against;
                normal = n;
                found = true;
            }
            if (found) return normal;
            // Not on a face plane (rounding): the face best aligned with the contact.
            float align = -2f;
            for (int i = 0; i < 6; i++)
            {
                int a = i >> 1;
                float3 n = (a == 0 ? axisX : a == 1 ? axisY : axisZ) * ((i & 1) == 0 ? 1f : -1f);
                float s = math.dot(n, contact);
                if (s > align) { align = s; normal = n; }
            }
            return normal;
        }
    }

    /// <summary>
    /// Collider entity id → what it is. Entries are made the first time a collider is
    /// hit and refreshed once per tick while it keeps being hit.
    /// </summary>
    sealed class ColliderCache : IDisposable
    {
        sealed class Entry
        {
            public Collider collider;
            public AgesMotionSurface surface;
            public AgesMotionBody body;
            public AgesCharacterMotor motor;
            public long stamp = -1;
        }

        public NativeHashMap<ulong, ColliderInfo> Map = new NativeHashMap<ulong, ColliderInfo>(256, Allocator.Persistent);
        readonly Dictionary<ulong, Entry> _entries = new Dictionary<ulong, Entry>(256);

        public void Clear()
        {
            _entries.Clear();
            Map.Clear();
        }

        public void Dispose()
        {
            if (Map.IsCreated) Map.Dispose();
            _entries.Clear();
        }

        /// <summary>Makes or refreshes the entry; returns the collider (null if it is gone).</summary>
        public Collider Touch(ulong id, long stamp)
        {
            if (!_entries.TryGetValue(id, out var e))
            {
                var collider = Resources.EntityIdToObject(EntityId.FromULong(id)) as Collider;
                if (collider == null) return null;
                e = new Entry
                {
                    collider = collider,
                    surface = collider.GetComponentInParent<AgesMotionSurface>(),
                    body = collider.GetComponentInParent<AgesMotionBody>(),
                };
                var motor = collider.GetComponent<AgesCharacterMotor>();
                e.motor = motor != null && motor.Capsule == collider ? motor : null;
                _entries.Add(id, e);
            }
            if (e.stamp == stamp) return e.collider;
            e.stamp = stamp;
            if (e.collider == null) return null;
            Map[id] = Describe(e);
            return e.collider;
        }

        static ColliderInfo Describe(Entry e)
        {
            var info = new ColliderInfo();
            if (e.motor != null) info.motor = e.motor.Handle.id;
            if (e.body != null && e.body.enabled && e.body.gameObject.activeInHierarchy) info.body = e.body.Id;
            if (e.surface != null)
            {
                info.surface = e.surface.surfaceId;
                if (e.surface.refuseStepUp) info.flags |= AgesMoveH.AGES_MOVE_HIT_NO_STEP_UP;
                if (e.surface.overrideWalkableAngle)
                {
                    info.flags |= AgesMoveH.AGES_MOVE_HIT_SLOPE_OVERRIDE;
                    info.slopeCos = math.cos(math.radians(e.surface.walkableAngle));
                }
            }
            if (e.collider is BoxCollider box)
            {
                var t = box.transform;
                Quaternion q = t.rotation;
                info.shape = ColliderShape.Box;
                info.center = t.TransformPoint(box.center);
                info.axisX = q * Vector3.right;
                info.axisY = q * Vector3.up;
                info.axisZ = q * Vector3.forward;
                info.half = math.abs((float3)box.size * 0.5f * (float3)t.lossyScale);
            }
            else if (e.collider is MeshCollider)
            {
                info.shape = ColliderShape.Mesh;
            }
            return info;
        }
    }
}
