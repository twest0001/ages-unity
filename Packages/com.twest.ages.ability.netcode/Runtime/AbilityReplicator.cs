// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ages.Netcode;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Ability.Netcode
{
    /// <summary>What a replicator has sent and received.</summary>
    public struct AbilityNetStats
    {
        public long MessagesSent, MessagesReceived, MessagePackets;
        public long OwnerStates, ProxyStates, OwnerBytes, ProxyBytes;
        public long StatesApplied, Errors, ForcedRejects;
    }

    /// <summary>
    /// Carries one ability world's messages and actor state over a link. The server sends each
    /// peer one packet of messages a flush, then the state of every actor that changed: the owner
    /// view to the actor's owner and the proxy view to everyone else. Main thread.
    /// </summary>
    public sealed unsafe class AbilityReplicator : IDisposable
    {
        const int MessagesPerPacket = 256;
        const int EarlyStates = 256;

        struct Remote
        {
            public AgesAbActor Actor;
            public ulong Owner;
        }

        readonly AbilityWorld _world;
        readonly INetLink _link;
        readonly bool _server;
        readonly Dictionary<ulong, Remote> _actors = new Dictionary<ulong, Remote>();
        readonly Dictionary<ulong, ulong> _netIds = new Dictionary<ulong, ulong>(); // actor handle -> net id
        readonly List<ulong> _peers = new List<ulong>();
        // Actors and peers that still need a full state, whatever the watermark says.
        readonly HashSet<ulong> _newActors = new HashSet<ulong>();
        readonly HashSet<ulong> _newPeers = new HashSet<ulong>();
        // State that arrived before the actor was spawned here: the latest per net id.
        readonly Dictionary<ulong, byte[]> _early = new Dictionary<ulong, byte[]>();
        AgesAbActor[] _dirty = new AgesAbActor[64];
        readonly List<AgesAbNetMsg> _outgoing = new List<AgesAbNetMsg>();
        AgesAbNetMsg[] _incoming = new AgesAbNetMsg[MessagesPerPacket];
        byte[] _packet = new byte[MessagesPerPacket * sizeof(AgesAbNetMsg)];
        ulong _watermark;
        int _tryActivate;
        AbilityNetStats _stats;

        public AbilityNetStats Stats => _stats;
        /// <summary>Server, for tests and demos: refuse every n-th activation a client asks for; 0 = off.</summary>
        public int RejectEvery { get; set; }

        public AbilityReplicator(AbilityWorld world, INetLink link, bool server)
        {
            _world = world ?? throw new ArgumentNullException(nameof(world));
            _link = link ?? throw new ArgumentNullException(nameof(link));
            _server = server;
            _link.Received += Receive;
        }

        public void Dispose() => _link.Received -= Receive;

        /// <summary>An actor both ends know by <paramref name="netId"/>; the owner is 0 for the server's own.</summary>
        public void Add(ulong netId, AgesAbActor actor, ulong ownerPeer)
        {
            _actors[netId] = new Remote { Actor = actor, Owner = ownerPeer };
            _netIds[actor.id] = netId;
            if (_server) _newActors.Add(netId);
            else if (_early.TryGetValue(netId, out var state))
            {
                _early.Remove(netId);
                Apply(actor, state, 0);
            }
        }

        public void Remove(ulong netId)
        {
            if (_actors.TryGetValue(netId, out var remote)) _netIds.Remove(remote.Actor.id);
            _actors.Remove(netId);
            _newActors.Remove(netId);
            _early.Remove(netId);
        }

        /// <summary>Server: a client that can now receive.</summary>
        public void AddPeer(ulong peer)
        {
            if (!_server || peer == 0 || _peers.Contains(peer)) return;
            _peers.Add(peer);
            _newPeers.Add(peer);
        }

        public void RemovePeer(ulong peer)
        {
            _peers.Remove(peer);
            _newPeers.Remove(peer);
        }

        /// <summary>Sends what the world queued and, on the server, what changed. Call after the world stepped.</summary>
        public void Flush()
        {
            if (!_world.IsCreated || !Abilities.Handle.IsAttached) return;
            Abilities.Handle.Complete();
            FlushMessages();
            if (_server) FlushState();
            AgesHost.DrainLog();
        }

        void FlushMessages()
        {
            AgesAbNetMsg* messages = null;
            ulong count = 0;
            if (Abilities.Api.net_outbox_get(Abilities.Context, _world.Handle, &messages, &count) < 0)
            {
                _stats.Errors++;
                return;
            }
            if (count == 0) return;
            if (_server)
            {
                // One packet per owner; messages about the server's own actors stay home.
                foreach (var peer in _peers)
                {
                    _outgoing.Clear();
                    for (ulong i = 0; i < count; i++)
                        if (_actors.TryGetValue(messages[i].actor_net_id, out var remote) && remote.Owner == peer)
                            _outgoing.Add(messages[i]);
                    SendMessages(peer);
                }
            }
            else
            {
                _outgoing.Clear();
                for (ulong i = 0; i < count; i++) _outgoing.Add(messages[i]);
                SendMessages(0);
            }
            if (Abilities.Api.net_outbox_consume(Abilities.Context, _world.Handle, count) < 0) _stats.Errors++;
        }

        void SendMessages(ulong peer)
        {
            for (int at = 0; at < _outgoing.Count; at += MessagesPerPacket)
            {
                int n = Math.Min(MessagesPerPacket, _outgoing.Count - at);
                for (int i = 0; i < n; i++)
                {
                    var message = _outgoing[at + i];
                    fixed (byte* into = &_packet[i * sizeof(AgesAbNetMsg)])
                        UnsafeUtility.MemCpy(into, &message, sizeof(AgesAbNetMsg));
                }
                _link.Send(peer, NetChannel.Messages, _packet, n * sizeof(AgesAbNetMsg));
                _stats.MessagesSent += n;
                _stats.MessagePackets++;
            }
        }

        void FlushState()
        {
            uint count = 0;
            ulong newest = _watermark;
            for (;;)
            {
                int result;
                fixed (AgesAbActor* into = _dirty)
                    result = Abilities.Api.net_dirty_actors(Abilities.Context, _world.Handle, _watermark, into,
                        (uint)_dirty.Length, &count, &newest);
                if (result == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                {
                    _dirty = new AgesAbActor[Math.Max((int)count, _dirty.Length * 2)];
                    continue;
                }
                if (result < 0)
                {
                    _stats.Errors++;
                    return;
                }
                break;
            }
            _watermark = newest;
            if (_peers.Count == 0)
            {
                _newActors.Clear();
                return;
            }

            // Changed actors go to everyone; new actors too; new peers get the rest.
            var changed = new HashSet<ulong>(_newActors);
            for (int i = 0; i < count; i++)
                if (_netIds.TryGetValue(_dirty[i].id, out var id)) changed.Add(id);
            foreach (var entry in _actors)
            {
                bool all = changed.Contains(entry.Key);
                if (!all && _newPeers.Count == 0) continue;
                byte[] owner = null, proxy = null;
                foreach (var peer in _peers)
                {
                    if (!all && !_newPeers.Contains(peer)) continue;
                    bool owns = entry.Value.Owner == peer;
                    ref byte[] state = ref owns ? ref owner : ref proxy;
                    state ??= Write(entry.Key, entry.Value.Actor,
                        owns ? AgesAbilityH.AGES_AB_AUDIENCE_OWNER : AgesAbilityH.AGES_AB_AUDIENCE_PROXY);
                    if (state == null) continue;
                    _link.Send(peer, NetChannel.State, state, state.Length);
                    if (owns)
                    {
                        _stats.OwnerStates++;
                        _stats.OwnerBytes += state.Length;
                    }
                    else
                    {
                        _stats.ProxyStates++;
                        _stats.ProxyBytes += state.Length;
                    }
                }
            }
            _newActors.Clear();
            _newPeers.Clear();
        }

        // A state packet: the net id (8 bytes, little-endian), then the library's blob.
        byte[] Write(ulong netId, AgesAbActor actor, int audience)
        {
            var sink = Sink.Begin(netId);
            var writer = new AgesWriter { write = Sink.Function };
            if (Abilities.Api.net_write_actor(Abilities.Context, _world.Handle, actor, audience, &writer) < 0)
            {
                _stats.Errors++;
                return null;
            }
            return sink.ToArray();
        }

        void Receive(ulong from, NetChannel channel, ArraySegment<byte> data)
        {
            if (!_world.IsCreated || !Abilities.Handle.IsAttached || data.Count == 0) return;
            Abilities.Handle.Complete();
            if (channel == NetChannel.Messages) ReceiveMessages(from, data);
            else if (!_server) ReceiveState(data);
            AgesHost.DrainLog();
            _world.DispatchEvents();
        }

        void ReceiveMessages(ulong from, ArraySegment<byte> data)
        {
            int size = sizeof(AgesAbNetMsg);
            if (data.Count % size != 0 || data.Count / size > MessagesPerPacket)
            {
                _stats.Errors++;
                Debug.LogWarning($"[ages:ability] dropped a {data.Count} byte message packet from peer {from}");
                return;
            }
            int count = data.Count / size;
            fixed (byte* bytes = &data.Array[data.Offset])
            fixed (AgesAbNetMsg* messages = _incoming)
            {
                UnsafeUtility.MemCpy(messages, bytes, data.Count);
                _stats.MessagesReceived += count;
                for (int i = 0; i < count; i++)
                {
                    // A forced mispredict is a real refusal: activation is inhibited while the
                    // server handles this one request.
                    Remote target = default;
                    bool refuse = _server && RejectEvery > 0 && messages[i].kind == AgesAbilityH.AGES_AB_MSG_TRY_ACTIVATE &&
                                  ++_tryActivate % RejectEvery == 0 &&
                                  _actors.TryGetValue(messages[i].actor_net_id, out target);
                    if (refuse)
                    {
                        _stats.ForcedRejects++;
                        Abilities.Api.activation_inhibit(Abilities.Context, _world.Handle, target.Actor, 1);
                    }
                    if (Abilities.Api.net_receive(Abilities.Context, _world.Handle, _server ? from : 0, messages + i, 1) < 0)
                        _stats.Errors++;
                    if (refuse) Abilities.Api.activation_inhibit(Abilities.Context, _world.Handle, target.Actor, 0);
                }
            }
        }

        void ReceiveState(ArraySegment<byte> data)
        {
            if (data.Count <= 8)
            {
                _stats.Errors++;
                return;
            }
            ulong netId = BitConverter.ToUInt64(data.Array, data.Offset);
            var blob = new byte[data.Count - 8];
            Array.Copy(data.Array, data.Offset + 8, blob, 0, blob.Length);
            if (_actors.TryGetValue(netId, out var remote)) Apply(remote.Actor, blob, 0);
            else if (_early.Count < EarlyStates || _early.ContainsKey(netId)) _early[netId] = blob;
        }

        void Apply(AgesAbActor actor, byte[] blob, int offset)
        {
            fixed (byte* bytes = &blob[offset])
                if (Abilities.Api.net_read_actor(Abilities.Context, _world.Handle, actor, bytes, (ulong)(blob.Length - offset)) < 0)
                    _stats.Errors++;
                else _stats.StatesApplied++;
        }

        // Collects an ages_writer's output behind a net id. Main thread.
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static class Sink
        {
            [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
            delegate int WriteFn(void* user, void* data, ulong size);

            static readonly WriteFn s_Write = Append;
            static readonly System.IO.MemoryStream s_Stream = new System.IO.MemoryStream();

            public static delegate* unmanaged[Cdecl]<void*, void*, ulong, int> Function =>
                (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write);

            public static System.IO.MemoryStream Begin(ulong netId)
            {
                s_Stream.SetLength(0);
                for (int i = 0; i < 8; i++) s_Stream.WriteByte((byte)(netId >> (8 * i)));
                return s_Stream;
            }

            [AOT.MonoPInvokeCallback(typeof(WriteFn))]
            static int Append(void* user, void* data, ulong size)
            {
                try
                {
                    s_Stream.Write(new ReadOnlySpan<byte>(data, checked((int)size)));
                    return AgesAbiH.AGES_OK;
                }
                catch (Exception e) // never let an exception cross into native code
                {
                    Debug.LogException(e);
                    return AgesAbiH.AGES_ERR_IO;
                }
            }
        }
    }
}
