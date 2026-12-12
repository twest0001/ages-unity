// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Water
{
    [Serializable]
    public struct Pontoon
    {
        [Tooltip("Body space, m (about the center of mass when that option is on).")] public Vector3 position;
        [Min(0.001f)] public float radius;
    }

    public enum BuoyancyMode { Pontoons = 1, BoxColliders = 2 }

    /// <summary>Makes a Rigidbody float.</summary>
    [AddComponentMenu("AGES/Water/Buoyancy")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // kept by OnEnable/OnDisable
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesBuoyancy : MonoBehaviour
    {
        [Tooltip("How the object floats: on pontoons or from its box colliders.")]
        public BuoyancyMode mode = BuoyancyMode.Pontoons;
        [Tooltip("Pontoon spheres that sample the water, in the body's space.")]
        public Pontoon[] pontoons = FourPontoons(new Vector3(0.5f, 0f, 0.5f), 0.4f);
        [Tooltip("Preset whose settings are used instead of the settings below.")]
        public AgesBuoyancyPreset preset;
        [Tooltip("Tuning values for the buoyancy forces.")]
        public BuoyancySettings settings = BuoyancySettings.Default;

        [Tooltip("Raised when the object enters the water.")]
        public UnityEvent enteredWater = new UnityEvent();
        [Tooltip("Raised when the object leaves the water.")]
        public UnityEvent exitedWater = new UnityEvent();

        internal static readonly List<AgesBuoyancy> Active = new List<AgesBuoyancy>();
        internal bool Dirty = true;
        internal int PresetVersion;
        internal AgesWaterFloater Floater;
        internal IWaterBodyAdapter Adapter;
        public bool IsInWater { get; private set; }
        public float SubmergedFraction { get; private set; }
        public float Immersion { get; private set; }
        public BuoyancySettings Settings => preset != null ? preset.settings : settings;

        public static Pontoon[] FourPontoons(Vector3 half, float radius) => new[]
        {
            new Pontoon { position = new Vector3(-half.x, half.y, -half.z), radius = radius },
            new Pontoon { position = new Vector3(-half.x, half.y, half.z), radius = radius },
            new Pontoon { position = new Vector3(half.x, half.y, half.z), radius = radius },
            new Pontoon { position = new Vector3(half.x, half.y, -half.z), radius = radius },
        };

        public void MarkDirty() => Dirty = true;

        void OnEnable()
        {
            Active.Add(this);
            Dirty = true;
        }

        void Reset()
        {
            if (WaterBodyAdapters.Physics?.Invoke(gameObject) == null && !TryGetComponent<Rigidbody>(out _))
                gameObject.AddComponent<Rigidbody>();
        }

        void OnDisable()
        {
            Active.Remove(this);
            IsInWater = false;
        }

        void OnValidate() => Dirty = true;

        internal void Report(in AgesWaterFloaterResult r)
        {
            bool was = IsInWater;
            IsInWater = (r.flags & AgesWaterH.AGES_WATER_RESULT_IN_WATER) != 0;
            SubmergedFraction = r.submerged_fraction;
            Immersion = r.immersion;
            if (IsInWater && !was) enteredWater.Invoke();
            else if (!IsInWater && was) exitedWater.Invoke();
        }
    }
}
