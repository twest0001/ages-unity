// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Owns an ability world in a scene. Actors without their own reference use the first one.</summary>
    [DefaultExecutionOrder(-200)]
    [AddComponentMenu("AGES/Ability/Ability World")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AbilityWorld.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // set and cleared by OnEnable and OnDisable
    public sealed class AbilityWorldHost : MonoBehaviour
    {
        [Tooltip("Abilities, effects, schemas, tags and cues registered when the world starts.")]
        public AbilityDatabase database;
        [Tooltip("Simulation settings for this ability world, such as seed and actor capacity.")]
        public AbilityWorldSettings settings = AbilityWorldSettings.Default;

        AbilityWorld _world;

        public static AbilityWorldHost Current { get; private set; }

        /// <summary>The world; created on first use while the component is enabled.</summary>
        public AbilityWorld World
        {
            get
            {
                if (_world == null && isActiveAndEnabled)
                {
                    _world = AbilityWorld.Create(database, settings);
                    _world.Cues.Library = database != null ? database.cues : null;
                }
                return _world;
            }
        }

        void OnEnable()
        {
            if (Current == null) Current = this;
            _ = World;
        }

        void OnDisable()
        {
            if (Current == this) Current = null;
            _world?.Dispose();
            _world = null;
        }
    }
}
