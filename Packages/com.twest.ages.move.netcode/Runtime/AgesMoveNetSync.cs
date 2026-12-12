// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Netcode;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Move.Netcode
{
    /// <summary>
    /// Connects one motion world to a net link. The server sends each character's
    /// state after every tick (full to its owner, pose to the others); a client
    /// sends its inputs, and re-simulates when the server disagrees. Both happen
    /// between ticks, so nothing else needs to change in the game's loop.
    /// Peer 0 is the server. Every peer runs the same tick length.
    /// </summary>
    public sealed unsafe class AgesMoveNetSync : IDisposable
    {
        // Recent inputs sent each tick, so a lost or late packet costs nothing.
        const uint InputsPerPacket = 6;
        const int StateBufferBytes = 4096;
        // netId (8) + size (4).
        const int Header = 12;

        sealed class Actor
        {
            public AgesCharacterMotor Motor;
            public ulong OwnerPeer;
        }

        sealed class Outbox
        {
            public byte[] Data = new byte[4096];
            public int Count;
        }

        struct Incoming
        {
            public ulong NetId;
            public int Offset, Size;
        }

        readonly AgesMotionWorld _world;
        readonly INetLink _link;
        readonly SortedDictionary<ulong, Actor> _actors = new SortedDictionary<ulong, Actor>();
        readonly SortedDictionary<ulong, Outbox> _outboxes = new SortedDictionary<ulong, Outbox>();
        readonly List<Incoming> _incoming = new List<Incoming>();
        byte[] _inbox = new byte[4096];
        int _inboxCount;
        NativeArray<AgesMoveNetPacket> _packets;
        NativeArray<byte> _pack;

        public bool IsServer { get; }
        public AgesMotionWorld World => _world;
        /// <summary>Corrections applied (client).</summary>
        public int Corrections { get; private set; }
        /// <summary>Ticks simulated again because of corrections (client).</summary>
        public int ResimulatedTicks { get; private set; }
        /// <summary>Packets the library refused (stale or for a character not here yet).</summary>
        public int Rejected { get; private set; }
        public long BytesSent { get; private set; }

        public AgesMoveNetSync(AgesMotionWorld world, INetLink link, bool server)
        {
            _world = world != null ? world : throw new ArgumentNullException(nameof(world));
            _link = link ?? throw new ArgumentNullException(nameof(link));
            IsServer = server;
            if (!world.networked)
            {
                // The library keeps prediction data only for networked worlds.
                world.networked = true;
                if (world.IsCreated)
                {
                    world.Release();
                    world.Create();
                }
            }
            _link.Received += OnReceived;
            world.BeforeTick += Receive;
            world.AfterTick += Send;
        }

        public void Dispose()
        {
            _link.Received -= OnReceived;
            if (_world != null)
            {
                _world.BeforeTick -= Receive;
                _world.AfterTick -= Send;
            }
            if (_packets.IsCreated) _packets.Dispose();
            if (_pack.IsCreated) _pack.Dispose();
        }

        /// <summary>Server: a client that is to receive states.</summary>
        public void AddPeer(ulong peer)
        {
            if (IsServer && peer != 0 && !_outboxes.ContainsKey(peer)) _outboxes.Add(peer, new Outbox());
        }

        public void RemovePeer(ulong peer) => _outboxes.Remove(peer);

        /// <summary>
        /// A networked character. netId is the same on every peer; ownerPeer is the
        /// client that drives it (0 = the server does).
        /// </summary>
        public void Register(ulong netId, AgesCharacterMotor motor, ulong ownerPeer)
        {
            bool mine = ownerPeer == _link.LocalPeer;
            var role = IsServer ? AgesMoveRole.Authority : mine ? AgesMoveRole.Autonomous : AgesMoveRole.Simulated;
            motor.SetNetworkRole(role, mine);
            _actors[netId] = new Actor { Motor = motor, OwnerPeer = ownerPeer };
            AddPeer(ownerPeer);
        }

        public void Unregister(ulong netId)
        {
            if (!_actors.TryGetValue(netId, out var actor)) return;
            _actors.Remove(netId);
            if (actor.Motor != null) actor.Motor.SetNetworkRole(AgesMoveRole.Standalone);
        }

        // ------------------------------------------------------------- receive

        void OnReceived(ulong from, NetChannel channel, ArraySegment<byte> data)
        {
            var bytes = data.Array;
            int at = data.Offset, end = data.Offset + data.Count;
            while (end - at >= Header)
            {
                ulong netId = BitConverter.ToUInt64(bytes, at);
                int size = BitConverter.ToInt32(bytes, at + 8);
                at += Header;
                if (size <= 0 || size > end - at) return;
                // A client may only drive its own character.
                if (!_actors.TryGetValue(netId, out var actor) || (IsServer && actor.OwnerPeer != from))
                {
                    Rejected++;
                }
                else
                {
                    if (_inbox.Length < _inboxCount + size) Array.Resize(ref _inbox, Math.Max(_inbox.Length * 2, _inboxCount + size));
                    Buffer.BlockCopy(bytes, at, _inbox, _inboxCount, size);
                    _incoming.Add(new Incoming { NetId = netId, Offset = _inboxCount, Size = size });
                    _inboxCount += size;
                }
                at += size;
            }
        }

        // Between ticks: hand the packets over, then re-simulate if a prediction was wrong.
        void Receive(AgesMotionWorld world)
        {
            if (_incoming.Count == 0 || !world.IsCreated) return;
            AgesCore.Reserve(ref _packets, _incoming.Count);
            long resim = AgesMoveH.AGES_MOVE_NO_TICK;
            fixed (byte* inbox = _inbox)
            {
                uint n = 0;
                foreach (var item in _incoming)
                {
                    if (!_actors.TryGetValue(item.NetId, out var actor) || !actor.Motor.IsRegistered) continue;
                    _packets[(int)n++] = new AgesMoveNetPacket
                    {
                        character = actor.Motor.Handle, data = inbox + item.Offset, size = (uint)item.Size,
                    };
                }
                var handle = MoveSystem.Handle;
                handle.Complete();
                if (handle.Api.net_receive(handle.Context, world.Handle,
                        (AgesMoveNetPacket*)NativeArrayUnsafeUtility.GetUnsafePtr(_packets), n, &resim) < 0)
                    Rejected++;
            }
            _incoming.Clear();
            _inboxCount = 0;
            if (resim == AgesMoveH.AGES_MOVE_NO_TICK || !world.TryGetStats(out var stats)) return;
            Corrections += (int)stats.corrections;
            ResimulatedTicks += (int)(world.Tick - resim);
            world.Resimulate(resim);
        }

        // ------------------------------------------------------------- send

        void Send(AgesMotionWorld world)
        {
            if (!world.IsCreated) return;
            AgesCore.Reserve(ref _pack, StateBufferBytes);
            var view = AgesCore.View(_pack);
            var handle = MoveSystem.Handle;
            handle.Complete();
            long tick = world.Tick - 1;
            uint size = 0;
            foreach (var pair in _actors)
            {
                var actor = pair.Value;
                if (!actor.Motor.IsRegistered) continue;
                if (!IsServer)
                {
                    if (actor.OwnerPeer == _link.LocalPeer &&
                        handle.Api.net_pack_inputs(handle.Context, actor.Motor.Handle, InputsPerPacket, &view, &size) >= 0)
                        Append(0, pair.Key, size);
                    continue;
                }
                foreach (var outbox in _outboxes)
                {
                    int audience = outbox.Key == actor.OwnerPeer ? AgesMoveH.AGES_MOVE_NET_OWNER : AgesMoveH.AGES_MOVE_NET_PROXY;
                    if (handle.Api.net_pack_state(handle.Context, actor.Motor.Handle, tick, audience, &view, &size) >= 0)
                        Append(outbox.Key, pair.Key, size);
                }
            }
            foreach (var outbox in _outboxes)
            {
                var o = outbox.Value;
                if (o.Count == 0) continue;
                _link.Send(outbox.Key, IsServer ? NetChannel.State : NetChannel.Messages, o.Data, o.Count);
                BytesSent += o.Count;
                o.Count = 0;
            }
        }

        void Append(ulong peer, ulong netId, uint size)
        {
            if (!_outboxes.TryGetValue(peer, out var o)) _outboxes.Add(peer, o = new Outbox());
            int need = o.Count + Header + (int)size;
            if (o.Data.Length < need) Array.Resize(ref o.Data, Math.Max(o.Data.Length * 2, need));
            BitConverter.TryWriteBytes(new Span<byte>(o.Data, o.Count, 8), netId);
            BitConverter.TryWriteBytes(new Span<byte>(o.Data, o.Count + 8, 4), (int)size);
            fixed (byte* to = &o.Data[o.Count + Header])
                UnsafeUtility.MemCpy(to, NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(_pack), size);
            o.Count = need;
        }
    }
}
