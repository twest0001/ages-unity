// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Netcode;

namespace Ages.Netcode
{
    /// <summary>
    /// A link over Netcode for GameObjects named messages. Each system uses its own name, so
    /// several share one <see cref="NetworkManager"/>. Create it once the manager is listening and
    /// dispose it before shutdown. Batch per frame: send one buffer per peer and channel.
    /// </summary>
    public sealed class NgoLink : INetLink, IDisposable
    {
        /// <summary>Largest buffer a peer accepts; anything longer is dropped.</summary>
        public const int MaxBytes = 1 << 20;

        readonly NetworkManager _manager;
        readonly string _messages, _state;
        byte[] _receive = new byte[1024];

        public event NetReceive Received;
        public ulong LocalPeer => _manager.IsServer ? NetworkManager.ServerClientId : _manager.LocalClientId;

        public NgoLink(NetworkManager manager, string name)
        {
            _manager = manager != null ? manager : throw new ArgumentNullException(nameof(manager));
            _messages = "ages." + name + ".msg";
            _state = "ages." + name + ".state";
            var custom = manager.CustomMessagingManager ?? throw new InvalidOperationException("NetworkManager is not listening");
            custom.RegisterNamedMessageHandler(_messages, OnMessages);
            custom.RegisterNamedMessageHandler(_state, OnState);
        }

        public void Dispose()
        {
            var custom = _manager != null ? _manager.CustomMessagingManager : null;
            if (custom == null) return;
            custom.UnregisterNamedMessageHandler(_messages);
            custom.UnregisterNamedMessageHandler(_state);
        }

        public void Send(ulong toPeer, NetChannel channel, byte[] data, int count)
        {
            if (data == null || count < 0 || count > data.Length || count > MaxBytes) throw new ArgumentException("bad buffer");
            using var writer = new FastBufferWriter(count + sizeof(int), Allocator.Temp);
            writer.WriteValueSafe(count);
            writer.WriteBytesSafe(data, count);
            // Both channels are sequenced by the transport; State readers tolerate any order anyway.
            _manager.CustomMessagingManager.SendNamedMessage(channel == NetChannel.Messages ? _messages : _state,
                toPeer, writer, NetworkDelivery.ReliableFragmentedSequenced);
        }

        void OnMessages(ulong sender, FastBufferReader reader) => Read(sender, NetChannel.Messages, reader);
        void OnState(ulong sender, FastBufferReader reader) => Read(sender, NetChannel.State, reader);

        void Read(ulong sender, NetChannel channel, FastBufferReader reader)
        {
            if (!reader.TryBeginRead(sizeof(int))) return;
            reader.ReadValue(out int count);
            if (count < 0 || count > MaxBytes || count > reader.Length - reader.Position) return;
            if (_receive.Length < count) _receive = new byte[count];
            reader.ReadBytesSafe(ref _receive, count);
            // A client only ever hears the server.
            Received?.Invoke(_manager.IsServer ? sender : NetworkManager.ServerClientId, channel,
                new ArraySegment<byte>(_receive, 0, count));
        }
    }
}
