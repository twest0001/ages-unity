// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Samples the water at this object every physics step.</summary>
    [AddComponentMenu("AGES/Water/Water Query")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesWaterQuery : MonoBehaviour
    {
        [Tooltip("Include waves in the water height, rather than only the base water level.")]
        public bool waves = true;
        public bool InWater { get; private set; }
        public Vector3 SurfacePosition { get; private set; }
        public Vector3 Normal { get; private set; } = Vector3.up;
        public Vector3 Flow { get; private set; }
        public float Immersion { get; private set; }
        public float Depth { get; private set; }

        void FixedUpdate()
        {
            var manager = AgesWaterManager.Instance;
            if (manager == null || !manager.TrySample(transform.position, waves, out var s))
            {
                InWater = false;
                return;
            }
            InWater = (s.flags & AgesWaterH.AGES_WATER_SAMPLE_IN_WATER) != 0;
            SurfacePosition = WaterSystem.V(s.surface_position);
            Normal = WaterSystem.V(s.normal);
            Flow = WaterSystem.V(s.velocity);
            Immersion = s.immersion;
            Depth = s.depth;
        }
    }
}
