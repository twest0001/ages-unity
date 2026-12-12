// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>Places agents at random distances along random lanes of the world's graph.</summary>
    [AddComponentMenu("AGES/Crowd/Crowd Spawner")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed unsafe class CrowdSpawner : MonoBehaviour
    {
        [Tooltip("Crowd world that receives the spawned agents.")]
        public CrowdWorld world;
        [Tooltip("Agent type that describes how the spawned agents walk.")]
        public CrowdAgentType agentType;
        [Min(0)] public int count = 200;
        [Tooltip("Random seed; the same seed gives the same spawn placement.")]
        public int seed = 1;
        public AgesCrowdAgent[] Agents { get; private set; }

        // Start runs after the world's Start (execution order -50).
        void Start()
        {
            if (world == null || agentType == null) return;
            world.Create();
            Spawn();
        }

        public void Spawn()
        {
            agentType.Register();
            var system = CrowdSystem.Handle;
            system.Complete();
            var info = new AgesCrowdGraphInfo { size = (uint)sizeof(AgesCrowdGraphInfo), version = AgesCrowdH.AGES_CROWD_GRAPH_INFO_VERSION };
            AgesCore.Check(system.Api.graph_info(system.Context, world.graph.Id, &info), "graph_info");

            var lanes = new List<(uint lane, float length)>();
            float total = 0;
            for (uint i = 0; i < info.lane_count; i++)
            {
                AgesCrowdLaneInfo li;
                AgesCore.Check(system.Api.lane_info(system.Context, world.graph.Id, i, &li), "lane_info");
                if (agentType.anyTags != 0 && (li.tags & agentType.anyTags) == 0) continue;
                if ((li.tags & agentType.excludeTags) != 0) continue;
                lanes.Add((i, li.length));
                total += li.length;
            }
            if (lanes.Count == 0) { Debug.LogWarning("[ages] crowd: no lane passes this agent type's tags", this); return; }

            var random = new System.Random(seed);
            var descs = new AgesCrowdAgentDesc[count];
            for (int i = 0; i < count; i++)
            {
                // Longer lanes get proportionally more agents.
                float at = (float)random.NextDouble() * total;
                int k = 0;
                while (k < lanes.Count - 1 && at > lanes[k].length) at -= lanes[k++].length;
                descs[i] = new AgesCrowdAgentDesc
                {
                    type_id = agentType.Id,
                    user = (ulong)i,
                    lane = lanes[k].lane,
                    distance = at,
                    goal = new AgesCrowdGoal { kind = AgesCrowdH.AGES_CROWD_GOAL_WANDER },
                };
            }
            Agents = world.CreateAgents(descs);
        }
    }
}
