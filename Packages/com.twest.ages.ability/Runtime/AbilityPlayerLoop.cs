// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Ability
{
    /// <summary>Steps the auto-step worlds in PreUpdate: after the hot-swap point, before scripts.</summary>
    static class AbilityPlayerLoop
    {
        struct AbilityStep { }

        public static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            var phases = loop.subSystemList;
            if (phases == null) return;
            for (int i = 0; i < phases.Length; i++)
            {
                if (phases[i].type != typeof(PreUpdate)) continue;
                var systems = phases[i].subSystemList ?? Array.Empty<PlayerLoopSystem>();
                foreach (var s in systems)
                    if (s.type == typeof(AbilityStep)) return;
                Array.Resize(ref systems, systems.Length + 1);
                systems[systems.Length - 1] = new PlayerLoopSystem { type = typeof(AbilityStep), updateDelegate = Update };
                phases[i].subSystemList = systems;
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void Update()
        {
            if (!Application.isPlaying) return;
            float dt = Time.deltaTime;
            if (dt <= 0) return;
            for (int i = 0; i < AbilityWorld.Live.Count; i++)
            {
                var world = AbilityWorld.Live[i];
                if (!world.AutoStep) continue;
                try { world.Step(dt); }
                catch (Exception e) { Debug.LogException(e); }
            }
        }
    }
}
