// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;

namespace Ages.Netcode
{
    /// <summary>
    /// Links in one process with latency, jitter and loss, deterministic from the seed. A lost
    /// transmission is repeated after a round trip (both channels are reliable). Messages between
    /// two peers keep their order; state buffers may overtake each other.
    /// </summary>
    public sealed class LoopbackNet
    {
        sealed class Endpoint : INetLink
        {
            public LoopbackNet Net;
            public ulong LocalPeer { get; set; }
            public event NetReceive Received;
            public void Send(ulong toPeer, NetChannel channel, byte[] data, int count) =>
                Net.Queue(LocalPeer, toPeer, channel, data, count);
            public void Deliver(ulong from, NetChannel channel, byte[] data) =>
                Received?.Invoke(from, channel, new ArraySegment<byte>(data));
        }

        struct Item
        {
            public long Due, Order;
            public ulong From, To;
            public NetChannel Channel;
            public byte[] Data;
        }

        readonly Dictionary<ulong, Endpoint> _endpoints = new Dictionary<ulong, Endpoint>();
        readonly List<Item> _flying = new List<Item>();
        readonly Dictionary<(ulong, ulong), long> _lastDue = new Dictionary<(ulong, ulong), long>();
        ulong _rng;
        long _order, _now;

        public int RoundTripMs = 100;
        public int JitterMs = 10;
        /// <summary>Per transmission, in thousandths.</summary>
        public int LossPermille;
        public long Retransmits { get; private set; }
        public bool Idle => _flying.Count == 0;

        public LoopbackNet(ulong seed = 1) => _rng = unchecked(seed * 0x9E3779B97F4A7C15UL + 1);

        public INetLink Link(ulong peer)
        {
            if (!_endpoints.TryGetValue(peer, out var e)) _endpoints.Add(peer, e = new Endpoint { Net = this, LocalPeer = peer });
            return e;
        }

        int Next(int below)
        {
            unchecked
            {
                _rng ^= _rng << 13;
                _rng ^= _rng >> 7;
                _rng ^= _rng << 17;
            }
            return below <= 0 ? 0 : (int)((_rng >> 16) % (ulong)below);
        }

        void Queue(ulong from, ulong to, NetChannel channel, byte[] data, int count)
        {
            if (data == null || count < 0 || count > data.Length) throw new ArgumentException("bad buffer");
            var copy = new byte[count];
            Array.Copy(data, copy, count);
            long due = _now + RoundTripMs / 2 + Next(JitterMs + 1);
            for (int tries = 0; tries < 8 && Next(1000) < LossPermille; tries++)
            {
                due += RoundTripMs + 33;
                Retransmits++;
            }
            if (channel == NetChannel.Messages)
            {
                if (_lastDue.TryGetValue((from, to), out long last) && due < last) due = last;
                _lastDue[(from, to)] = due;
            }
            _flying.Add(new Item { Due = due, Order = ++_order, From = from, To = to, Channel = channel, Data = copy });
        }

        /// <summary>Delivers everything due by <paramref name="nowMs"/>, earliest first.</summary>
        public void Update(long nowMs)
        {
            _now = nowMs;
            for (;;)
            {
                int next = -1;
                for (int i = 0; i < _flying.Count; i++)
                    if (_flying[i].Due <= nowMs && (next < 0 || _flying[i].Due < _flying[next].Due ||
                        (_flying[i].Due == _flying[next].Due && _flying[i].Order < _flying[next].Order)))
                        next = i;
                if (next < 0) return;
                var item = _flying[next];
                _flying.RemoveAt(next);
                if (_endpoints.TryGetValue(item.To, out var e)) e.Deliver(item.From, item.Channel, item.Data);
            }
        }
    }
}
