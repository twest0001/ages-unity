// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Clips
{
    /// <summary>A recorded match that can be played, paused and scrubbed. AGES Replay provides one when it is installed (see the Replay bridge); a game can provide its own.</summary>
    public interface IReplayTransport
    {
        string Name { get; }
        bool Available { get; }
        bool Playing { get; }
        double Time { get; }
        double Duration { get; }
        float Speed { get; set; }
        void Play();
        void Pause();
        void Seek(double time);
        /// <summary>Objects the replay camera can follow while the replay plays.</summary>
        IEnumerable<Transform> Subjects { get; }
    }

    /// <summary>Where the replay camera finds a transport: the first registered one that is available.</summary>
    public static class ReplayTransports
    {
        static readonly List<System.Func<IReplayTransport>> s_factories = new List<System.Func<IReplayTransport>>();

        public static void Register(System.Func<IReplayTransport> factory)
        {
            if (!s_factories.Contains(factory)) s_factories.Add(factory);
        }

        public static IReplayTransport Find()
        {
            foreach (var f in s_factories)
            {
                var t = f();
                if (t != null && t.Available) return t;
            }
            return null;
        }
    }
}
