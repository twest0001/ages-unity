// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Physics
{
    /// <summary>
    /// The AGES world's place in Unity's frame: it steps right after every
    /// FixedUpdate, and poses interpolated bodies before each Update.
    /// </summary>
    public static class PhysicsLoop
    {
        struct AgesPhysicsStep { }
        struct AgesPhysicsInterpolate { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        public static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            bool changed = Insert(ref loop, typeof(FixedUpdate), typeof(FixedUpdate.ScriptRunBehaviourFixedUpdate), true,
                                  new PlayerLoopSystem { type = typeof(AgesPhysicsStep), updateDelegate = Step });
            changed |= Insert(ref loop, typeof(Update), typeof(Update.ScriptRunBehaviourUpdate), false,
                              new PlayerLoopSystem { type = typeof(AgesPhysicsInterpolate), updateDelegate = Interpolate });
            if (changed) PlayerLoop.SetPlayerLoop(loop);
        }

        static bool Insert(ref PlayerLoopSystem loop, System.Type phaseType, System.Type anchor, bool after, PlayerLoopSystem system)
        {
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != phaseType) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == system.type)) return false;
                int at = list.FindIndex(s => s.type == anchor);
                list.Insert(at < 0 ? list.Count : at + (after ? 1 : 0), system);
                phase.subSystemList = list.ToArray();
                return true;
            }
            return false;
        }

        static void Step()
        {
            if (!Application.isPlaying) return;
            var worlds = AgesPhysicsWorld.Worlds;
            for (int i = 0; i < worlds.Count; i++)
            {
                var w = worlds[i];
                if (w != null && w.isActiveAndEnabled && w.autoSimulate) w.Simulate(Time.fixedDeltaTime);
            }
        }

        static void Interpolate()
        {
            if (!Application.isPlaying) return;
            float alpha = Time.fixedDeltaTime > 0 ? Mathf.Clamp01((Time.time - Time.fixedTime) / Time.fixedDeltaTime) : 1f;
            var worlds = AgesPhysicsWorld.Worlds;
            for (int i = 0; i < worlds.Count; i++)
                if (worlds[i] != null) worlds[i].Interpolate(alpha);
        }
    }
}
