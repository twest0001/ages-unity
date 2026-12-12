// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>The part of a storm a phase stands for. Looks and other systems key on this.</summary>
    public enum StormPhaseKind
    {
        [InspectorName("Calm or preparation")] Calm,
        [InspectorName("Build-up")] BuildUp,
        [InspectorName("Landfall peak")] Peak,
        [InspectorName("Eye")] Eye,
        [InspectorName("Back wall")] BackWall,
        [InspectorName("Aftermath")] Aftermath,
    }

    public enum StormType
    {
        Thunderstorm,
        Gale,
        Hail,
        [InspectorName("Ice storm")] IceStorm,
        Flood,
        Hurricane,
        Custom,
    }

    public enum PrecipitationKind
    {
        Rain,
        Hail,
        [InspectorName("Ice and sleet")] Ice,
    }

    /// <summary>What a phase does to the power grid. Lights listen to this.</summary>
    public enum StormPowerEvent
    {
        [InspectorName("No change")] Keep,
        [InspectorName("Power goes out")] Out,
        [InspectorName("Power comes back")] Restore,
    }

    /// <summary>The numbers a phase blends between. Everything is in physical units.</summary>
    [Serializable]
    public struct StormValues
    {
        [AgesUnit("m/s"), Tooltip("Steady wind speed in meters per second (30 m/s is a strong gale, 60 m/s a major hurricane).")]
        [Min(0)] public float windSpeed;
        [Tooltip("How violent the gusts are: 0 = none, 1 = normal for the phase, 2 = very gusty.")]
        [Range(0f, 2f)] public float gustiness;
        [Tooltip("Compass direction the wind blows toward, in degrees around the up axis (0 = +Z, 90 = +X).")]
        public float windDirectionDeg;
        [Tooltip("Rain, hail or ice intensity, 0 to 1.")]
        [Range(0f, 1f)] public float precipitation;
        [Tooltip("Fraction of the sky covered by cloud.")]
        [Range(0f, 1f)] public float cloudCoverage;
        [Tooltip("Multiplier on the cloud density: darker, heavier clouds above 1.")]
        [Range(0f, 3f)] public float cloudDensity;
        [Tooltip("Lightning strikes per minute.")]
        [Min(0)] public float lightningPerMinute;
        [Tooltip("Flood water height in meters above its normal level.")]
        public float waterLevelM;

        public static StormValues Lerp(in StormValues a, in StormValues b, float t) => new StormValues
        {
            windSpeed = Mathf.Lerp(a.windSpeed, b.windSpeed, t),
            gustiness = Mathf.Lerp(a.gustiness, b.gustiness, t),
            windDirectionDeg = Mathf.LerpAngle(a.windDirectionDeg, b.windDirectionDeg, t),
            precipitation = Mathf.Lerp(a.precipitation, b.precipitation, t),
            cloudCoverage = Mathf.Lerp(a.cloudCoverage, b.cloudCoverage, t),
            cloudDensity = Mathf.Lerp(a.cloudDensity, b.cloudDensity, t),
            lightningPerMinute = Mathf.Lerp(a.lightningPerMinute, b.lightningPerMinute, t),
            waterLevelM = Mathf.Lerp(a.waterLevelM, b.waterLevelM, t),
        };

        public static StormValues Calm => new StormValues
        {
            windSpeed = 2.5f, gustiness = 0.3f, windDirectionDeg = 60f, precipitation = 0f,
            cloudCoverage = 0.25f, cloudDensity = 1f, lightningPerMinute = 0f, waterLevelM = 0f,
        };
    }

    [Serializable]
    public sealed class StormPhase
    {
        [Tooltip("Shown on the timeline.")]
        public string name = "Phase";
        public StormPhaseKind kind;
        [Min(1f), Tooltip("Length of the phase in seconds.")]
        public float durationSeconds = 60f;
        [Tooltip("Values at the start of the phase.")]
        public StormValues from = StormValues.Calm;
        [Tooltip("Values at the end of the phase.")]
        public StormValues to = StormValues.Calm;
        [Tooltip("How the values move from start to end: a straight line is the default.")]
        public AnimationCurve ease = AnimationCurve.Linear(0f, 0f, 1f, 1f);
        [Tooltip("What falls from the sky in this phase.")]
        public PrecipitationKind precipitationKind;
        [Min(0f), Tooltip("Seconds at the end of this phase spent blending into the next one (values and look).")]
        public float crossfadeSeconds = 20f;
        [Tooltip("Whether the power grid fails or comes back at the start of this phase.")]
        public StormPowerEvent power;
    }

    /// <summary>A scheduled gust of wind: it rises over a few seconds, peaks and falls away.</summary>
    public readonly struct StormGust
    {
        public readonly float Start, Duration, Peak, DirectionOffsetDeg;
        public StormGust(float start, float duration, float peak, float directionOffsetDeg)
        { Start = start; Duration = duration; Peak = peak; DirectionOffsetDeg = directionOffsetDeg; }
        public float End => Start + Duration;

        /// <summary>0 to 1 envelope: a quick rise over a quarter of the gust and a slower fall.</summary>
        public float Envelope(float time)
        {
            float u = (time - Start) / Duration;
            if (u <= 0f || u >= 1f) return 0f;
            const float attack = 0.25f;
            return u < attack ? Smooth(u / attack) : Smooth((1f - u) / (1f - attack));
        }

        static float Smooth(float x) => x * x * (3f - 2f * x);
    }

    /// <summary>A scheduled lightning strike. Light arrives at <see cref="Time"/>, thunder after <see cref="ThunderDelay"/>.</summary>
    public readonly struct StormStrike
    {
        public readonly float Time, AzimuthDeg, DistanceM, Intensity;
        public readonly int Flashes;
        public StormStrike(float time, float azimuthDeg, float distanceM, float intensity, int flashes)
        { Time = time; AzimuthDeg = azimuthDeg; DistanceM = distanceM; Intensity = intensity; Flashes = flashes; }
        public const float SpeedOfSound = 343f;
        public float ThunderDelay => DistanceM / SpeedOfSound;
        public Vector3 DirectionFromCamera => Quaternion.Euler(0f, AzimuthDeg, 0f) * Vector3.forward;
    }

    /// <summary>Everything the storm is doing at one moment.</summary>
    public struct StormState
    {
        public float Time;
        public int PhaseIndex, NextPhaseIndex;
        public StormPhaseKind Kind, NextKind;
        public PrecipitationKind Precipitation;
        /// <summary>0 to 1 progress through the current phase.</summary>
        public float PhaseProgress;
        /// <summary>0 to 1: how far the current phase has blended into the next one (look and values).</summary>
        public float BlendToNext;
        /// <summary>Phase values with the gust applied to wind speed and direction.</summary>
        public StormValues Values;
        /// <summary>Wind speed without the gust.</summary>
        public float SteadyWindSpeed;
        /// <summary>0 to 1: how much of a gust is blowing right now.</summary>
        public float GustEnvelope;
        /// <summary>Time to the next gust start, or a negative number when there is none.</summary>
        public float SecondsToNextGust;
        public bool Finished;

        /// <summary>Weight of one phase kind in the current blend (the two kinds in the blend sum to 1).</summary>
        public float WeightOf(StormPhaseKind kind)
        {
            float w = 0f;
            if (Kind == kind) w += 1f - BlendToNext;
            if (NextKind == kind) w += BlendToNext;
            return w;
        }
    }
}
