// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Replay
{
    public enum ReplayChannelKind : uint
    {
        Transform = AgesReplayH.AGES_REPLAY_CHANNEL_TRANSFORM,
        Bytes = AgesReplayH.AGES_REPLAY_CHANNEL_BYTES,
        VarBytes = AgesReplayH.AGES_REPLAY_CHANNEL_VARBYTES,
    }

    public enum ReplayInterp : uint
    {
        Step = AgesReplayH.AGES_REPLAY_INTERP_STEP,
        Transform = AgesReplayH.AGES_REPLAY_INTERP_TRANSFORM,
        Float32 = AgesReplayH.AGES_REPLAY_INTERP_F32,
    }

    [Serializable]
    public struct ReplayChannel
    {
        [UnityEngine.Tooltip("Name of the channel, used to match recorded data to playback.")]
        public string name;
        [UnityEngine.Tooltip("What the channel stores: a transform, fixed-size bytes, or variable-size bytes.")]
        public ReplayChannelKind kind;
        /// <summary>Transform: 48. Bytes: exact size. VarBytes: the largest value.</summary>
        [UnityEngine.Tooltip("Transform: 48. Bytes: exact size. VarBytes: the largest value.")]
        public int size;
        [UnityEngine.Tooltip("How playback fills in values between two recorded samples: hold, transform blend, or float blend.")]
        public ReplayInterp interp;

        public static ReplayChannel Transform(string name = "transform") =>
            new ReplayChannel { name = name, kind = ReplayChannelKind.Transform, size = 48, interp = ReplayInterp.Transform };

        public static ReplayChannel Bytes(string name, int size, ReplayInterp interp = ReplayInterp.Step) =>
            new ReplayChannel { name = name, kind = ReplayChannelKind.Bytes, size = size, interp = interp };

        public static ReplayChannel VarBytes(string name, int maxSize) =>
            new ReplayChannel { name = name, kind = ReplayChannelKind.VarBytes, size = maxSize, interp = ReplayInterp.Step };
    }

    /// <summary>The channel table of one class: what a recorded object of that class holds.</summary>
    public sealed class ReplayChannelLayout
    {
        readonly List<ReplayChannel> _channels = new List<ReplayChannel>();

        public IReadOnlyList<ReplayChannel> Channels => _channels;
        public int Count => _channels.Count;
        public ReplayChannel this[int i] => _channels[i];

        /// <summary>Adds a channel and returns its index.</summary>
        public int Add(ReplayChannel c)
        {
            Validate(c);
            if (_channels.Count >= AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS)
                throw new InvalidOperationException($"a replay class holds at most {AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS} channels");
            uint id = AgesCore.NameId(c.name);
            foreach (var other in _channels)
                if (AgesCore.NameId(other.name) == id)
                    throw new ArgumentException($"channel '{c.name}' is already in the layout (or its name id collides with '{other.name}')");
            _channels.Add(c);
            return _channels.Count - 1;
        }

        public int IndexOf(string name)
        {
            uint id = AgesCore.NameId(name);
            for (int i = 0; i < _channels.Count; i++)
                if (AgesCore.NameId(_channels[i].name) == id) return i;
            return -1;
        }

        static void Validate(ReplayChannel c)
        {
            if (string.IsNullOrEmpty(c.name)) throw new ArgumentException("a channel needs a name");
            switch (c.kind)
            {
                case ReplayChannelKind.Transform:
                    if (c.size != 48) throw new ArgumentException("a transform channel is 48 bytes");
                    break;
                case ReplayChannelKind.Bytes:
                    if (c.size <= 0 || c.size > AgesReplayFormatH.AGES_REPLAY_MAX_FIXED_BYTES)
                        throw new ArgumentException($"'{c.name}': a fixed channel holds 1..{AgesReplayFormatH.AGES_REPLAY_MAX_FIXED_BYTES} bytes");
                    if (c.interp == ReplayInterp.Float32 && c.size % 4 != 0)
                        throw new ArgumentException($"'{c.name}': float interpolation needs a size that is a multiple of 4");
                    break;
                case ReplayChannelKind.VarBytes:
                    if (c.size <= 0 || c.size > AgesReplayFormatH.AGES_REPLAY_MAX_VAR_BYTES)
                        throw new ArgumentException($"'{c.name}': a variable channel holds at most {AgesReplayFormatH.AGES_REPLAY_MAX_VAR_BYTES} bytes");
                    break;
                default:
                    throw new ArgumentException($"'{c.name}': unknown channel kind {c.kind}");
            }
        }

        /// <summary>Fills <paramref name="into"/> (Count entries) with the native channel descriptions.</summary>
        public unsafe void Fill(AgesReplayChannelDesc* into)
        {
            for (int i = 0; i < _channels.Count; i++)
            {
                var c = _channels[i];
                into[i] = new AgesReplayChannelDesc
                {
                    name_id = AgesCore.NameId(c.name),
                    kind = (uint)c.kind,
                    size = (uint)c.size,
                    interp = (uint)c.interp,
                };
            }
        }

        public override string ToString()
        {
            var sb = new StringBuilder();
            foreach (var c in _channels) sb.Append(c.name).Append(':').Append(c.kind).Append('[').Append(c.size).Append("] ");
            return sb.ToString().TrimEnd();
        }
    }
}
