// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Netcode;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Move.Netcode
{
    /// <summary>
    /// Makes a Character Motor a predicted network object: the server owns the truth,
    /// the owning client predicts, everyone else interpolates. Drive the motor on the
    /// owner (and on the server for server-owned characters). Do not add a
    /// NetworkTransform: this replaces it.
    /// </summary>
    [AddComponentMenu("AGES/Movement/Motor Network")]
    [RequireComponent(typeof(AgesCharacterMotor), typeof(NetworkObject))]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/Motor.png")]
    [HelpURL("Packages/com.twest.ages.move.netcode/Documentation~/index.md")]
    public sealed class AgesMotorNetwork : NetActor
    {
        AgesMoveNetHost _host;

        public AgesCharacterMotor Motor => GetComponent<AgesCharacterMotor>();

        public override void OnNetworkSpawn()
        {
            var motor = Motor;
            _host = AgesMoveNetHost.For(AgesMotionWorld.For(motor), NetworkManager);
            _host.Sync.Register(NetId, motor, PeerOfOwner());
        }

        public override void OnNetworkDespawn()
        {
            if (_host != null && _host.Sync != null) _host.Sync.Unregister(NetId);
        }

        protected override void OnOwnershipChanged(ulong previous, ulong current)
        {
            if (IsSpawned && _host != null && _host.Sync != null) _host.Sync.Register(NetId, Motor, PeerOfOwner());
        }

        // Peer 0 is the server; a client knows only whether the object is its own.
        ulong PeerOfOwner()
        {
            if (IsServer) return OwnerPeer;
            return IsOwner ? NetworkManager.LocalClientId : ulong.MaxValue;
        }
    }
}
