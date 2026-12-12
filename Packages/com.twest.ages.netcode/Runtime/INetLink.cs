// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.Netcode
{
    public enum NetChannel : byte
    {
        /// <summary>Reliable and ordered: messages arrive once, in the order sent.</summary>
        Messages = 0,
        /// <summary>Reliable but unordered relative to messages; the reader drops stale ones.</summary>
        State = 1,
    }

    public delegate void NetReceive(ulong fromPeer, NetChannel channel, ArraySegment<byte> data);

    /// <summary>One endpoint of a connection set. Peer 0 is the server.</summary>
    public interface INetLink
    {
        ulong LocalPeer { get; }
        /// <summary>The buffer is copied before the call returns.</summary>
        void Send(ulong toPeer, NetChannel channel, byte[] data, int count);
        event NetReceive Received;
    }
}
