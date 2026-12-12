// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Wind;
using UnityEngine;

namespace Ages.Props.Bridges
{
    /// <summary>Feeds AGES Wind into the wind-liftable props. Present only when the AGES Wind package is installed.</summary>
    static class WindBridge
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install() => PropWind.Source = Sample;

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor() => Install();
#endif

        static bool Sample(Vector3 position, out Vector3 velocity)
        {
            var world = WindWorld.Main;
            if (world != null && world.IsRunning) return world.Sample(position, out velocity);
            velocity = default;
            return false;
        }
    }
}
