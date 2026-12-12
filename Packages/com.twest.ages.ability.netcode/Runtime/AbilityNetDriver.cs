// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Netcode;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Ability.Netcode
{
    /// <summary>
    /// Sits beside a NetworkManager: makes the ability world when it starts listening (a server
    /// world on a server or host, else a client world) and sends the world's traffic once a frame.
    /// </summary>
    [RequireComponent(typeof(NetworkManager))]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Ability/Ability Net Driver")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.ability.netcode/Editor/Icons/AgesAbilityNetcodeComponent.png")]
    public sealed class AbilityNetDriver : MonoBehaviour
    {
        [Tooltip("Content registered on every peer; it must be the same everywhere.")]
        public AbilityDatabase database;
        [Tooltip("Settings used when this driver creates its ability world, such as seed, network mode and auto-stepping.")]
        public AbilityWorldSettings settings = AbilityWorldSettings.Default;

        static readonly List<AbilityNetDriver> s_Drivers = new List<AbilityNetDriver>();

        NetworkManager _manager;
        NgoLink _link;

        public AbilityWorld World { get; private set; }
        public AbilityReplicator Replicator { get; private set; }

        public static AbilityNetDriver For(NetworkManager manager)
        {
            foreach (var driver in s_Drivers)
                if (driver._manager == manager)
                {
                    driver.EnsureStarted();
                    return driver.World != null ? driver : null;
                }
            return null;
        }

        void OnEnable()
        {
            _manager = GetComponent<NetworkManager>();
            s_Drivers.Add(this);
            _manager.OnServerStarted += EnsureStarted;
            _manager.OnClientStarted += EnsureStarted;
            _manager.OnServerStopped += Stopped;
            _manager.OnClientStopped += Stopped;
            _manager.OnClientConnectedCallback += Connected;
            _manager.OnClientDisconnectCallback += Disconnected;
        }

        void OnDisable()
        {
            s_Drivers.Remove(this);
            if (_manager != null)
            {
                _manager.OnServerStarted -= EnsureStarted;
                _manager.OnClientStarted -= EnsureStarted;
                _manager.OnServerStopped -= Stopped;
                _manager.OnClientStopped -= Stopped;
                _manager.OnClientConnectedCallback -= Connected;
                _manager.OnClientDisconnectCallback -= Disconnected;
            }
            Stop();
        }

        // Scene objects can spawn before the started callbacks, so For() starts too.
        void EnsureStarted()
        {
            if (World != null || _manager == null || !_manager.IsListening || _manager.CustomMessagingManager == null) return;
            bool server = _manager.IsServer;
            var s = settings;
            s.netMode = server ? AgesAbilityH.AGES_AB_NET_SERVER : AgesAbilityH.AGES_AB_NET_CLIENT;
            World = AbilityWorld.Create(database, s);
            World.Cues.Library = database != null ? database.cues : null;
            _link = new NgoLink(_manager, "ability");
            Replicator = new AbilityReplicator(World, _link, server);
            if (server)
                foreach (var peer in _manager.ConnectedClientsIds)
                    Connected(peer);
        }

        void Connected(ulong clientId)
        {
            if (Replicator != null && _manager.IsServer && clientId != NetworkManager.ServerClientId)
                Replicator.AddPeer(clientId);
        }

        void Disconnected(ulong clientId) => Replicator?.RemovePeer(clientId);

        void Stopped(bool wasHost) => Stop();

        void Stop()
        {
            Replicator?.Dispose();
            _link?.Dispose();
            World?.Dispose();
            Replicator = null;
            _link = null;
            World = null;
        }

        // After scripts have run and before the transport sends at the end of the frame.
        void LateUpdate() => Replicator?.Flush();
    }
}
