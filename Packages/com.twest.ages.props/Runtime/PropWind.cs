// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Props
{
    /// <summary>Where props get their wind from. The AGES Wind bridge plugs in when that package is installed.</summary>
    public static class PropWind
    {
        /// <summary>Returns the wind at a position (m/s, world space) and true, or false when it has none.</summary>
        public delegate bool Sampler(Vector3 position, out Vector3 velocity);

        /// <summary>Set by a bridge or by the game; null means only <see cref="Fallback"/> applies.</summary>
        public static Sampler Source;

        /// <summary>Constant wind used when no sampler is set or it has no answer (a storm director can drive this).</summary>
        public static Vector3 Fallback;

        /// <summary>The wind at a position from the source, else the fallback.</summary>
        public static Vector3 At(Vector3 position)
        {
            if (Source != null && Source(position, out var v)) return v;
            return Fallback;
        }
    }

    /// <summary>The force model of a wind-liftable prop. Pure functions, so they test without a scene.</summary>
    public static class PropWindMath
    {
        /// <summary>Air density in kg per cubic meter.</summary>
        public const float AirDensity = 1.2f;

        /// <summary>Drag plus lift in newtons on a body. Below <paramref name="threshold"/> m/s of relative wind nothing happens.</summary>
        public static Vector3 Force(Vector3 wind, Vector3 bodyVelocity, float area, float dragCoefficient, float liftCoefficient, float threshold)
        {
            var rel = wind - bodyVelocity;
            float speed = rel.magnitude;
            if (speed <= threshold || speed < 1e-4f) return Vector3.zero;
            float q = 0.5f * AirDensity * area * speed;
            var drag = rel * (q * dragCoefficient);
            // Lift builds up above the threshold and acts upward; it is what throws flat things around.
            float over = Mathf.Clamp01((speed - threshold) / Mathf.Max(0.01f, threshold));
            var lift = Vector3.up * (q * speed * liftCoefficient * over);
            return drag + lift;
        }

        /// <summary>Wind speed at which a body of this mass starts to slide on the ground (drag equals friction).</summary>
        public static float SlideSpeed(float mass, float area, float dragCoefficient, float friction)
        {
            float k = 0.5f * AirDensity * area * dragCoefficient;
            return k <= 0f ? float.PositiveInfinity : Mathf.Sqrt(Mathf.Max(0f, friction) * mass * 9.81f / k);
        }

        /// <summary>Wind speed at which lift alone beats the weight.</summary>
        public static float LiftSpeed(float mass, float area, float liftCoefficient)
        {
            float k = 0.5f * AirDensity * area * liftCoefficient;
            return k <= 0f ? float.PositiveInfinity : Mathf.Sqrt(mass * 9.81f / k);
        }
    }
}
