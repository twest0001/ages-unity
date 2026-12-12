// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Stream
{
    /// <summary>Ticks the worlds at the end of PreLateUpdate, so cameras have moved.</summary>
    static class StreamingLoop
    {
        struct AgesStreamingUpdate { }

        public static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(PreLateUpdate)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == typeof(AgesStreamingUpdate))) return;
                list.Add(new PlayerLoopSystem { type = typeof(AgesStreamingUpdate), updateDelegate = Run });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void Run()
        {
            if (!Application.isPlaying) return;
            var worlds = StreamingWorld.Live;
            for (int i = 0; i < worlds.Count; i++)
            {
                var world = worlds[i];
                if (!world.autoUpdate || !world.isActiveAndEnabled) continue;
                try { world.Tick(Time.deltaTime); }
                catch (Exception e) { Debug.LogException(e, world); }
            }
        }
    }
}
