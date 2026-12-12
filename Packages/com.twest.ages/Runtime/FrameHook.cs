// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages
{
    /// <summary>
    /// Runs at the very start of each frame, before any script: queued swaps happen
    /// here (editor), and library logs reach the console.
    /// </summary>
    public static class FrameHook
    {
        struct AgesFrameStart { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(Initialization)) continue;
                var list = new System.Collections.Generic.List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == typeof(AgesFrameStart))) return;
                list.Insert(0, new PlayerLoopSystem { type = typeof(AgesFrameStart), updateDelegate = Run });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void Run()
        {
            HotSwap.ProcessPending();
            AgesHost.DrainLog();
        }
    }
}
