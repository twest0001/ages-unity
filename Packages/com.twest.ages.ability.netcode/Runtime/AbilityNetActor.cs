// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Netcode;
using UnityEngine;

namespace Ages.Ability.Netcode
{
    /// <summary>
    /// Puts an Ability Actor on the network. The net id is the NetworkObjectId, the object's owner
    /// is the client that may drive it, and roles follow from ownership and server status. Ownership
    /// is read at spawn; changing it afterwards is not supported.
    /// </summary>
    [RequireComponent(typeof(AbilityActor))]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Ability/Ability Net Actor")]
    [UnityEngine.Icon("Packages/com.twest.ages.ability.netcode/Editor/Icons/AgesAbilityNetcodeComponent.png")]
    public sealed class AbilityNetActor : NetActor, IAbilityActorRegistrar
    {
        AbilityNetDriver _driver;
        ulong _netId;

        public AbilityActor Actor => GetComponent<AbilityActor>();
        public AbilityNetDriver Driver => _driver;

        public override void OnNetworkSpawn()
        {
            _driver = AbilityNetDriver.For(NetworkManager);
            if (_driver == null)
            {
                Debug.LogError($"{name}: the NetworkManager needs an Ability Net Driver", this);
                return;
            }
            _netId = NetId;
            var actor = Actor;
            var identity = new ActorNetIdentity { netId = _netId, ownerPeer = OwnerPeer, role = (int)NetRole };
            actor.Register(_driver.World, identity);
            _driver.Replicator.Add(_netId, actor.Handle, identity.ownerPeer);
        }

        public override void OnNetworkDespawn()
        {
            if (_driver != null) _driver.Replicator?.Remove(_netId);
            _driver = null;
        }
    }
}
