// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Replay;
using UnityEngine;

namespace Ages.Clips.Bridges
{
    /// <summary>Lets the replay camera drive an AGES Replay player in the scene: play, pause, speed, scrub, and follow its objects. Present only when AGES Replay is installed.</summary>
    sealed class ReplayPlayerTransport : IReplayTransport
    {
        readonly ReplayPlayer _player;
        ReplayPlayerTransport(ReplayPlayer p) { _player = p; }

        public string Name => "AGES Replay";
        public bool Available => _player != null && _player.HasSource;
        public bool Playing => _player.IsPlaying;
        public double Time => _player.Time - _player.StartTime;
        public double Duration => _player.Duration;
        public float Speed { get => _player.Speed; set => _player.Speed = value; }
        public void Play() => _player.Play();
        public void Pause() => _player.Pause();
        public void Seek(double time) => _player.Seek(_player.StartTime + time);
        public IEnumerable<Transform> Subjects => _player.Proxies.Where(p => p != null).Select(p => p.transform);

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install() => ReplayTransports.Register(Find);

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor() => Install();
#endif

        static ReplayPlayerTransport s_last;

        static IReplayTransport Find()
        {
            if (s_last != null && s_last._player != null) return s_last;
            var p = Object.FindAnyObjectByType<ReplayPlayer>();
            s_last = p != null ? new ReplayPlayerTransport(p) : null;
            return s_last;
        }
    }
}
