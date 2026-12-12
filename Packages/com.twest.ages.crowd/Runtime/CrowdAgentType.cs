// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Crowd
{
    public enum CrowdRepresentation { None = 0, ActorHigh = 1, ActorLow = 2, Instance = 3 }

    /// <summary>How one kind of agent walks. Numbers left at zero keep the library's default.</summary>
    [CreateAssetMenu(menuName = "AGES/Crowd/Agent Type")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdAsset.png")]
    public sealed class CrowdAgentType : ScriptableObject
    {
        [Min(0)] public float radius = 0.3f;
        [Min(0)] public float walkSpeed = 1.4f;
        [Range(0, 0.9f)] public float speedVariance = 0.2f;
        [Min(0)] public float maxAcceleration;
        [Min(0)] public float wanderDistance;
        [Tooltip("Agents steer around each other while walking.")]
        public bool avoidance = true;
        [Tooltip("Agents that stand still are also avoided instead of walked through.")]
        public bool standingAvoidance = true;
        [Tooltip("Agents wait in a queue at a closed lane instead of walking up to it and turning back.")]
        public bool queueAtClosedLanes = true;
        [Tooltip("Raise events when an agent enters or leaves a lane.")]
        public bool laneEvents;
        public CrowdRepresentation[] representation =
        {
            CrowdRepresentation.ActorHigh, CrowdRepresentation.ActorLow, CrowdRepresentation.Instance, CrowdRepresentation.None,
        };
        [Tooltip("The agent walks lanes with any of these bits (0 = all).")] public uint anyTags;
        [Tooltip("The agent never walks lanes with any of these tag bits.")]
        public uint excludeTags;
        [SerializeField, HideInInspector] ulong id;

        public ulong Id
        {
            get
            {
                if (id == 0) id = System.BitConverter.ToUInt64(System.Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
        }

        public unsafe void Register()
        {
            var t = CrowdSystem.DefaultAgentType();
            if (radius > 0) t.radius = radius;
            if (walkSpeed > 0)
            {
                t.walk_speed = walkSpeed;
                t.max_speed = Mathf.Max(t.max_speed, walkSpeed * (1 + speedVariance));
            }
            t.speed_variance = speedVariance;
            if (maxAcceleration > 0) t.max_acceleration = maxAcceleration;
            if (wanderDistance > 0) t.wander_distance = wanderDistance;
            t.flags = (speedVariance > 0 ? AgesCrowdH.AGES_CROWD_TYPE_SPEED_VARIANCE : 0u)
                    | (avoidance ? AgesCrowdH.AGES_CROWD_TYPE_AVOIDANCE : 0u)
                    | (standingAvoidance ? AgesCrowdH.AGES_CROWD_TYPE_STANDING_AVOIDANCE : 0u)
                    | (queueAtClosedLanes ? AgesCrowdH.AGES_CROWD_TYPE_WAIT_SLOTS : 0u)
                    | (laneEvents ? AgesCrowdH.AGES_CROWD_TYPE_LANE_EVENTS : 0u);
            for (int i = 0; i < AgesCrowdH.AGES_CROWD_LOD_COUNT; i++)
                t.lod_representation[i] = i < representation.Length ? (uint)representation[i] : 0u;
            t.lane_filter = new AgesCrowdTagFilter { any = anyTags, none = excludeTags };
            CrowdSystem.RegisterAgentType(Id, t);
        }
    }
}
