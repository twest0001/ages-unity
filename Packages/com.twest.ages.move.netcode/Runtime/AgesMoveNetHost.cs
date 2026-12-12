// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Netcode;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Move.Netcode
{
    /// <summary>
    /// Runs movement prediction over the scene's NetworkManager. Added to the motion
    /// world by the first AgesMotorNetwork that spawns.
    /// </summary>
    [AddComponentMenu("AGES/Movement/Net Host")]
    [RequireComponent(typeof(AgesMotionWorld))]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/World.png")]
    [HelpURL("Packages/com.twest.ages.move.netcode/Documentation~/index.md")]
    public sealed class AgesMoveNetHost : MonoBehaviour
    {
        NgoLink _link;
        NetworkManager _manager;

        public AgesMoveNetSync Sync { get; private set; }

        /// <summary>The sync for a spawned object; made on first use, while the manager is listening.</summary>
        internal static AgesMoveNetHost For(AgesMotionWorld world, NetworkManager manager)
        {
            var host = world.GetComponent<AgesMoveNetHost>();
            if (host == null) host = world.gameObject.AddComponent<AgesMoveNetHost>();
            if (host.Sync == null || host._manager != manager) host.Open(manager);
            return host;
        }

        void Open(NetworkManager manager)
        {
            Close();
            _manager = manager;
            _link = new NgoLink(manager, "move");
            var world = GetComponent<AgesMotionWorld>();
            world.Create();
            Sync = new AgesMoveNetSync(world, _link, manager.IsServer);
            if (manager.IsServer)
            {
                foreach (var peer in manager.ConnectedClientsIds) Sync.AddPeer(peer);
                manager.OnClientConnectedCallback += Sync.AddPeer;
                manager.OnClientDisconnectCallback += Sync.RemovePeer;
            }
        }

        void Close()
        {
            if (Sync == null) return;
            if (_manager != null)
            {
                _manager.OnClientConnectedCallback -= Sync.AddPeer;
                _manager.OnClientDisconnectCallback -= Sync.RemovePeer;
            }
            Sync.Dispose();
            Sync = null;
            _link.Dispose();
            _link = null;
        }

        void OnDisable() => Close();
    }
}
