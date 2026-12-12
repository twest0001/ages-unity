// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;

namespace Ages.Replay
{
    public enum ReplayPlaybackState
    {
        NoSource = (int)AgesReplayH.AGES_REPLAY_PSTATE_NO_SOURCE,
        Loading = (int)AgesReplayH.AGES_REPLAY_PSTATE_LOADING,
        Playing = (int)AgesReplayH.AGES_REPLAY_PSTATE_PLAYING,
        WaitingData = (int)AgesReplayH.AGES_REPLAY_PSTATE_WAITING_DATA,
        Seeking = (int)AgesReplayH.AGES_REPLAY_PSTATE_SEEKING,
        Ended = (int)AgesReplayH.AGES_REPLAY_PSTATE_ENDED,
        Failed = (int)AgesReplayH.AGES_REPLAY_PSTATE_FAILED,
    }

    public struct ReplayMarker
    {
        public uint Index;
        public double Start, End;
        public string Name, Group, Meta;
        public ulong DataSize;
    }

    /// <summary>What a timeline needs from playback. ReplayPlayer implements it; tests fake it.</summary>
    public interface IReplayBackend
    {
        ReplayPlaybackState State { get; }
        double Time { get; }
        double StartTime { get; }
        double Duration { get; }
        uint Tick { get; }
        bool IsLive { get; }
        bool IsPlaying { get; }
        float Speed { get; set; }
        bool Loop { get; set; }
        IReadOnlyList<double> KeyframeTimes { get; }
        IReadOnlyList<ReplayMarker> Markers { get; }
        void Play();
        void Pause();
        void Seek(double time);
        void JumpToLive();
    }
}
