// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>Something the library does not drive (player, vehicle) that agents avoid.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnDisable empties the list
    [AddComponentMenu("AGES/Crowd/Crowd Obstacle")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed unsafe class CrowdObstacle : MonoBehaviour
    {
        [Min(0)] public float radius = 0.5f;

        Vector3 _last, _velocity;
        static readonly List<CrowdObstacle> s_Live = new List<CrowdObstacle>();

        void OnEnable()
        {
            _last = transform.position;
            _velocity = Vector3.zero;
            s_Live.Add(this);
        }

        void OnDisable() => s_Live.Remove(this);

        void OnDrawGizmosSelected()
        {
            var c = transform.position;
            Gizmos.color = new Color(1f, 0.6f, 0.2f, 0.08f);
            Gizmos.DrawSphere(c, radius);
            Gizmos.color = new Color(1f, 0.6f, 0.2f, 0.9f);
            Gizmos.DrawWireSphere(c, radius);
        }

        void Update()
        {
            if (Time.deltaTime <= 0) return;
            _velocity = (transform.position - _last) / Time.deltaTime;
            _last = transform.position;
        }

        public static void Apply(CrowdWorld world)
        {
            using var array = new NativeArray<AgesCrowdObstacle>(s_Live.Count, Allocator.Temp);
            var data = (AgesCrowdObstacle*)array.GetUnsafePtr();
            for (int i = 0; i < s_Live.Count; i++)
            {
                var o = s_Live[i];
                data[i] = new AgesCrowdObstacle
                {
                    id = (ulong)(i + 1),
                    position = CrowdSystem.Vec(o.transform.position),
                    velocity = CrowdSystem.Vec(o._velocity),
                    radius = o.radius,
                };
            }
            world.SetObstacles(data, s_Live.Count);
        }
    }
}
