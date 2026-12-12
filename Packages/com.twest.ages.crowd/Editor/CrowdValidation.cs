// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Crowd.Editor
{
    /// <summary>Batch check: -executeMethod Ages.Crowd.Editor.CrowdValidation.Run</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class CrowdValidation
    {
        static int s_Failed;

        static void Check(bool ok, string what)
        {
            if (!ok) s_Failed++;
            Debug.Log((ok ? "AGES-PASS crowd: " : "AGES-FAIL crowd: ") + what);
        }

        public static void Run()
        {
            bool ok = Validate();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The same checks without closing the Editor.</summary>
        public static bool Validate()
        {
            s_Failed = 0;
            GameObject root = null;
            LaneProfile profile = null;
            LaneGraphAsset graph = null;
            CrowdAgentType type = null;
            try
            {
                foreach (var (cname, managed, size) in AgesCrowdH.Structs)
                    if (size != 0) Check(Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf(managed) == size, "size of " + cname);

                profile = ScriptableObject.CreateInstance<LaneProfile>();
                graph = ScriptableObject.CreateInstance<LaneGraphAsset>();
                type = ScriptableObject.CreateInstance<CrowdAgentType>();
                root = new GameObject("crowd validation");
                var builder = root.AddComponent<LaneGraphBuilder>();
                builder.output = graph;
                var shape = new GameObject("street").AddComponent<LaneShape>();
                shape.transform.SetParent(root.transform, false);
                shape.profile = profile;

                var first = builder.Cook();
                var second = builder.Cook();
                Check(first.Length > 0, "a street cooks");
                Check(Convert.ToBase64String(first) == Convert.ToBase64String(second), "cooking is repeatable");

                var world = root.AddComponent<CrowdWorld>();
                world.graph = graph;
                world.capacity = 64;
                world.Create();
                type.Register();
                var agents = world.CreateAgents(new[]
                {
                    new AgesCrowdAgentDesc
                    {
                        type_id = type.Id, lane = 0, distance = 1,
                        goal = new AgesCrowdGoal { kind = AgesCrowdH.AGES_CROWD_GOAL_WANDER },
                    },
                });
                Check(world.TryGetState(agents[0], out var before), "an agent is created on a lane");
                for (int i = 0; i < 60; i++) { world.BeginFrame(1f / 60); world.FinishFrame(); }
                Check(world.TryGetState(agents[0], out var after), "the agent survives 60 frames");
                Check(Vector3.Distance(CrowdSystem.Vec(before.position), CrowdSystem.Vec(after.position)) > 0.2f, "the agent walks");
                Check(CrowdSystem.Handle.SaveState().Length > 0, "state saves");
                world.DestroyWorld();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(false, "no exception");
            }
            finally
            {
                if (root != null) UnityEngine.Object.DestroyImmediate(root);
                if (profile != null) UnityEngine.Object.DestroyImmediate(profile);
                if (graph != null) UnityEngine.Object.DestroyImmediate(graph);
                if (type != null) UnityEngine.Object.DestroyImmediate(type);
            }
            return s_Failed == 0;
        }
    }
}
