// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Netcode;

namespace Ages.Netcode
{
    /// <summary>Values of AGES_AB_ROLE_* and their equivalents in other systems.</summary>
    public enum NetRole
    {
        Authority = 0,
        Autonomous = 1,
        Simulated = 2,
    }

    /// <summary>Base of a networked AGES object: its id and role from the NetworkObject.</summary>
    public abstract class NetActor : NetworkBehaviour
    {
        /// <summary>The same on every peer.</summary>
        public ulong NetId => NetworkObjectId;

        /// <summary>Server: the remote peer that may drive this object; 0 = none (server or host owned).</summary>
        public ulong OwnerPeer => IsServer && OwnerClientId != NetworkManager.ServerClientId ? OwnerClientId : 0UL;

        public NetRole NetRole => IsServer ? NetRole.Authority : IsOwner ? NetRole.Autonomous : NetRole.Simulated;
    }
}
