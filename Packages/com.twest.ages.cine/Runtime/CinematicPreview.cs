// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cine
{
    /// <summary>
    /// Scrub preview outside Play mode: evaluates a player's sequence at a time and writes the result to
    /// the bound scene objects. Stop puts every animated value back. Events, finished callbacks and audio
    /// do not run in a preview. Start and Stop are for the editor; nothing here runs in a player build.
    /// </summary>
    public static class CinematicPreview
    {
        static CinematicWorld s_World;
        static CinematicWorld.Instance s_Instance;
        static CinematicPlayer s_Player;
        static int s_Revision;

        public static bool Active => s_Instance != null;
        public static CinematicPlayer Player => s_Player;

        /// <summary>True when the preview shows `player`'s sequence as it is now (an edit makes it stale).</summary>
        public static bool IsCurrentFor(CinematicPlayer player) =>
            s_Instance != null && s_Player == player && player && player.sequence && player.sequence.Revision == s_Revision;

        /// <summary>Begin previewing `player`. False in Play mode, without a sequence, or when the library is missing.</summary>
        public static bool Start(CinematicPlayer player)
        {
            if (Application.isPlaying || !player || !player.sequence) return false;
            Stop();
            var world = CinematicWorld.Current;
            var inst = world.Add(player);
            if (inst == null) { Release(world); return false; }
            s_World = world;
            s_Instance = inst;
            s_Player = player;
            s_Revision = player.sequence.Revision;
            // Playing then pausing makes the library capture the values it is about to change.
            world.Play(inst, 1f, 0, 0);
            world.Pause(inst);
            return true;
        }

        /// <summary>Move the preview to `seconds` and write the scene.</summary>
        public static void Scrub(double seconds)
        {
            if (s_Instance == null || !s_World) return;
            s_World.SetTime(s_Instance, seconds, scrub: true);
            s_World.Step(0f);
        }

        /// <summary>End the preview and restore everything it changed.</summary>
        public static void Stop()
        {
            var world = s_World;
            var inst = s_Instance;
            s_World = null; s_Instance = null; s_Player = null;
            if (!world) return;
            if (inst != null) world.Remove(inst);
            Release(world);
        }

        static void Release(CinematicWorld world)
        {
            if (world && world.gameObject) CinematicWorld.Kill(world.gameObject);
        }
    }
}
