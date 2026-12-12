// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Wind;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>
    /// Where characters read the wind: the AGES wind world when one is running, any Wind Vortex, plus a uniform wind
    /// and a provider that any other system (a weather timeline, a gust script) can set.
    /// </summary>
    public static class CharacterWind
    {
        /// <summary>A wind (m/s) added everywhere.</summary>
        public static Vector3 Uniform;

        /// <summary>Extra wind (m/s) by position; null for none.</summary>
        public static Func<Vector3, Vector3> Provider;

        /// <summary>Whether to read the AGES wind world.</summary>
        public static bool UseWindWorld = true;

        /// <summary>Whether to add the air of every enabled <see cref="WindVortex"/>.</summary>
        public static bool UseVortices = true;

        /// <summary>The wind velocity (m/s) at a position.</summary>
        public static Vector3 Sample(Vector3 position)
        {
            Vector3 v = Uniform;
            if (UseWindWorld)
            {
                var world = WindWorld.Main;
                if (world != null && world.IsRunning && world.Sample(position, out var w)) v += w;
            }
            if (UseVortices) v += WindVortex.Sample(position);
            if (Provider != null) v += Provider(position);
            return v;
        }

        /// <summary>Clears every override (tests, scene changes).</summary>
        public static void Reset()
        {
            Uniform = Vector3.zero;
            Provider = null;
            UseWindWorld = true;
            UseVortices = true;
        }
    }
}
