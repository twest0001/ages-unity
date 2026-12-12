// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using UnityEngine;

namespace Ages.Crowd.Tests
{
    public sealed class CrowdQueueTests
    {
        [Test]
        public void AgentsStoppedByAClosedLaneQueueWithoutOverlapping()
        {
            var root = new GameObject("crowd queue test");
            var profile = ScriptableObject.CreateInstance<LaneProfile>();
            var graph = ScriptableObject.CreateInstance<LaneGraphAsset>();
            var type = ScriptableObject.CreateInstance<CrowdAgentType>();
            CrowdWorld world = null;
            try
            {
                var builder = root.AddComponent<LaneGraphBuilder>();
                builder.output = graph;
                // Two 40 m streets in a line: lane 0 runs on into lane 2.
                for (int i = 0; i < 2; i++)
                {
                    var shape = new GameObject("street " + i).AddComponent<LaneShape>();
                    shape.transform.SetParent(root.transform, false);
                    shape.profile = profile;
                    shape.points[0] = new LaneShape.Point { position = new Vector3(0, 0, 40 * i) };
                    shape.points[1] = new LaneShape.Point { position = new Vector3(0, 0, 40 * i + 40) };
                }
                builder.Cook();

                world = root.AddComponent<CrowdWorld>();
                world.graph = graph;
                world.capacity = 64;
                world.Create();
                type.Register();
                world.SetLanesOpen(new uint[] { 2, 3 }, false);

                var descs = new AgesCrowdAgentDesc[5];
                for (int i = 0; i < descs.Length; i++)
                    descs[i] = new AgesCrowdAgentDesc
                    {
                        type_id = type.Id, lane = 0, distance = 7f * i,
                        goal = new AgesCrowdGoal { kind = AgesCrowdH.AGES_CROWD_GOAL_WANDER },
                    };
                var agents = world.CreateAgents(descs);
                for (int i = 0; i < 1800; i++) { world.BeginFrame(1f / 30); world.FinishFrame(); }

                Assert.AreEqual(5u, world.Stats().waiting, "every walker waits at the closed lane");
                float closest = float.MaxValue;
                for (int i = 0; i < agents.Length; i++)
                    for (int j = i + 1; j < agents.Length; j++)
                    {
                        Assert.IsTrue(world.TryGetState(agents[i], out var a));
                        Assert.IsTrue(world.TryGetState(agents[j], out var b));
                        closest = Mathf.Min(closest, Vector3.Distance(CrowdSystem.Vec(a.position), CrowdSystem.Vec(b.position)));
                    }
                Assert.Greater(closest, 1.7f * type.radius, "waiting walkers keep a diameter apart");

                world.SetLanesOpen(new uint[] { 2, 3 }, true);
                for (int i = 0; i < 120; i++) { world.BeginFrame(1f / 30); world.FinishFrame(); }
                Assert.AreEqual(0u, world.Stats().waiting, "opening the lane releases the queue");
            }
            finally
            {
                if (world != null && world.IsCreated) world.DestroyWorld();
                Object.DestroyImmediate(root);
                Object.DestroyImmediate(profile);
                Object.DestroyImmediate(graph);
                Object.DestroyImmediate(type);
            }
        }
    }
}
