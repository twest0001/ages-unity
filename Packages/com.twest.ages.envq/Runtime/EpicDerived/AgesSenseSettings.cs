// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AISenseConfig.h, AISenseConfig_Sight.h,
//           AISenseConfig_Hearing.h, AISenseConfig_Touch.h and AIPerceptionTypes.h (FAISenseAffiliationFilter);
//           Private/Perception/AISense.cpp (config constructors)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using UnityEngine;

namespace Ages.Envq
{
    [Flags]
    public enum AgesAffiliation { None = 0, Friendlies = 1, Neutrals = 2, Enemies = 4, All = 7 }

    public enum AgesSense { None = -1, Sight = 0, Hearing = 1, Touch = 2, Damage = 3, Team = 4, Prediction = 5, Host = 6 }

    [Serializable]
    public sealed class AgesSenseOptions
    {
        [Tooltip("Turn this sense on.")]
        public bool enabled;
        [Tooltip("Who this sense detects.")] public AgesAffiliation affiliation = AgesAffiliation.Enemies;
        [Tooltip("Seconds until a stimulus expires. 0 = never.")] [Min(0)] public float maxAge;
    }

    /// <summary>A listener's senses and what it does with old stimuli.</summary>
    [CreateAssetMenu(menuName = "AGES/Environment Queries/Sense Settings", fileName = "Senses")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/Perception.png")]
    [Ages.EditorKit.AgesDefaultAsset("Environment Query")]
    public sealed class AgesSenseSettings : ScriptableObject
    {
        [Tooltip("Sense that wins when several senses report the same entity.")]
        public AgesSense dominantSense = AgesSense.Sight;
        [Tooltip("Forget an entity once every stimulus about it has expired.")] public bool forgetStale;

        [Header("Sight")]
        [Tooltip("Sight sense options.")]
        public AgesSenseOptions sight = new AgesSenseOptions { enabled = true };
        [Tooltip("How far in meters the listener can first see a target.")]
        [Min(0)] public float sightRadius = 30f;
        [Tooltip("A seen target is lost beyond this distance.")] [Min(0)] public float loseSightRadius = 35f;
        [Tooltip("Half of the view cone, in degrees.")] [Range(0, 180)] public float peripheralVisionHalfAngle = 90f;
        [Tooltip("Seen again without a check within this distance of where it was last seen. Negative = off.")]
        public float autoSuccessRange = -1f;
        [Tooltip("Meters the view cone's origin is moved behind the eye, so targets close behind the eye are still seen.")]
        [Min(0)] public float pointOfViewBackwardOffset;
        [Tooltip("Targets closer than this many meters are seen regardless of the view cone.")]
        [Min(0)] public float nearClippingRadius;

        [Header("Hearing")]
        [Tooltip("Hearing sense options.")]
        public AgesSenseOptions hearing = new AgesSenseOptions { enabled = true };
        [Tooltip("How far in meters the listener can hear a noise.")]
        [Min(0)] public float hearingRange = 30f;

        [Header("Other senses")]
        [Tooltip("Touch sense options.")]
        public AgesSenseOptions touch = new AgesSenseOptions { enabled = true, affiliation = AgesAffiliation.All };
        [Tooltip("Damage sense options.")]
        public AgesSenseOptions damage = new AgesSenseOptions { enabled = true, affiliation = AgesAffiliation.All };
        [Tooltip("Team sense options, for stimuli shared by teammates.")]
        public AgesSenseOptions team = new AgesSenseOptions { enabled = true, affiliation = AgesAffiliation.All };
        [Tooltip("Prediction sense options.")]
        public AgesSenseOptions prediction = new AgesSenseOptions { enabled = true, affiliation = AgesAffiliation.All };
        [Tooltip("Host sense options, for stimuli reported by game code.")]
        public AgesSenseOptions host = new AgesSenseOptions { affiliation = AgesAffiliation.All };

        static AgesEnvqSenseConfig Config(AgesSenseOptions o) => new AgesEnvqSenseConfig
        {
            enabled = o.enabled ? 1u : 0u,
            affiliation = (uint)o.affiliation,
            max_age = o.maxAge,
        };

        /// <summary>The flat config the library copies.</summary>
        public unsafe AgesEnvqListenerConfig Cook()
        {
            var s = Config(sight);
            s.range = sightRadius;
            s.lose_range = Mathf.Max(sightRadius, loseSightRadius);
            s.peripheral_half_angle = peripheralVisionHalfAngle * Mathf.Deg2Rad;
            s.auto_success_range = autoSuccessRange;
            s.backward_offset = pointOfViewBackwardOffset;
            s.near_clip_radius = nearClippingRadius;
            var h = Config(hearing);
            h.range = hearingRange;
            return new AgesEnvqListenerConfig
            {
                size = (uint)sizeof(AgesEnvqListenerConfig),
                version = AgesEnvqDefsH.AGES_ENVQ_LISTENER_CONFIG_VERSION,
                dominant_sense = (int)dominantSense,
                flags = forgetStale ? AgesEnvqDefsH.AGES_ENVQ_LISTENER_FORGET_STALE : 0u,
                senses_0 = s,
                senses_1 = h,
                senses_2 = Config(touch),
                senses_3 = Config(damage),
                senses_4 = Config(team),
                senses_5 = Config(prediction),
                senses_6 = Config(host),
            };
        }
    }
}
