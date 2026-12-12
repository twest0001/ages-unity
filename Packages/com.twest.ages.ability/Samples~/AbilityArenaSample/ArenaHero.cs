// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>A fighter: who it aims at and where it stands.</summary>
    [RequireComponent(typeof(AbilityActor))]
    public sealed class ArenaHero : MonoBehaviour
    {
        public int team;
        [HideInInspector] public AbilityActor target;

        AbilityActor _actor;
        public AbilityActor Actor => _actor != null ? _actor : (_actor = GetComponent<AbilityActor>());
    }
}
