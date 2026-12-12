// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>The storm types: each fills a timeline with phases that make sense for that kind of weather.</summary>
    public static class StormPresets
    {
        public static readonly StormType[] Types =
        {
            StormType.Thunderstorm, StormType.Gale, StormType.Hail, StormType.IceStorm, StormType.Flood, StormType.Hurricane,
        };

        public static string Describe(StormType type)
        {
            switch (type)
            {
                case StormType.Thunderstorm: return "Rain, gusts and frequent lightning. About 9 minutes.";
                case StormType.Gale: return "Violent wind with little rain, branches and loose objects fly. About 8 minutes.";
                case StormType.Hail: return "Hail on a squall front with some lightning. About 8 minutes.";
                case StormType.IceStorm: return "Freezing rain and sleet, dark and still, a long cold aftermath. About 9 minutes.";
                case StormType.Flood: return "Steady heavy rain and rising water that stays high after the storm. About 11 minutes.";
                case StormType.Hurricane: return "Wall of wind, a calm eye with blue sky, then the back wall from the other side. About 14 minutes.";
                default: return "Your own phases.";
            }
        }

        /// <summary>Replaces the phases (and gust and lightning settings) of <paramref name="timeline"/> with those of a storm type.</summary>
        public static void Fill(StormTimeline timeline, StormType type)
        {
            var phases = timeline.phases;
            phases.Clear();
            timeline.stormType = type;
            timeline.gusts = new StormGustSettings();
            timeline.lightning = new StormLightningSettings();
            switch (type)
            {
                case StormType.Thunderstorm:
                    phases.Add(P("Calm afternoon", StormPhaseKind.Calm, 60, V(3, .3f, 60, 0, .25f, 1, 0, 0), V(3.5f, .4f, 60, 0, .3f, 1, 0, 0), 20));
                    phases.Add(P("Build-up", StormPhaseKind.BuildUp, 120, V(4, .6f, 60, .05f, .45f, 1.1f, .5f, 0), V(11, 1f, 55, .35f, .8f, 1.5f, 3, 0), 25));
                    phases.Add(P("Landfall peak", StormPhaseKind.Peak, 150, V(15, 1.4f, 50, .9f, .98f, 2f, 8, 0), V(20, 1.6f, 45, 1, 1, 2.2f, 10, 0), 25, StormPowerEvent.Out));
                    phases.Add(P("Back wall", StormPhaseKind.BackWall, 70, V(14, 1.2f, 40, .6f, .9f, 1.8f, 4, 0), V(8, .7f, 40, .25f, .6f, 1.4f, 1.5f, 0), 20));
                    phases.Add(P("Aftermath", StormPhaseKind.Aftermath, 140, V(4, .3f, 40, 0, .35f, .9f, 0, 0), V(2, .2f, 40, 0, .25f, .8f, 0, 0), 0, StormPowerEvent.Restore));
                    break;
                case StormType.Gale:
                    phases.Add(P("Calm", StormPhaseKind.Calm, 55, V(4, .4f, 80, 0, .3f, 1, 0, 0), V(5, .5f, 80, 0, .35f, 1, 0, 0), 20));
                    phases.Add(P("Build-up", StormPhaseKind.BuildUp, 110, V(6, .8f, 80, .05f, .5f, 1.1f, 0, 0), V(20, 1.4f, 85, .3f, .85f, 1.5f, .3f, 0), 25));
                    phases.Add(P("Gale peak", StormPhaseKind.Peak, 170, V(26, 1.8f, 90, .4f, .95f, 1.8f, 1, 0), V(32, 2f, 95, .45f, .95f, 1.9f, 1.5f, 0), 25, StormPowerEvent.Out));
                    phases.Add(P("Back wall", StormPhaseKind.BackWall, 80, V(24, 1.5f, 100, .3f, .85f, 1.5f, .5f, 0), V(10, .8f, 110, .1f, .5f, 1.2f, 0, 0), 20));
                    phases.Add(P("Aftermath", StormPhaseKind.Aftermath, 130, V(5, .3f, 110, 0, .3f, .9f, 0, 0), V(2, .2f, 110, 0, .2f, .8f, 0, 0), 0, StormPowerEvent.Restore));
                    break;
                case StormType.Hail:
                    phases.Add(P("Calm", StormPhaseKind.Calm, 50, V(3, .3f, 30, 0, .25f, 1, 0, 0), V(3, .3f, 30, 0, .3f, 1, 0, 0), 20));
                    phases.Add(P("Squall build-up", StormPhaseKind.BuildUp, 100, V(4, .6f, 30, 0, .5f, 1.3f, 1, 0), V(12, 1.1f, 35, .15f, .9f, 1.8f, 4, 0), 25));
                    phases.Add(P("Hail core", StormPhaseKind.Peak, 130, V(14, 1.3f, 40, .8f, 1, 2.1f, 6, 0), V(16, 1.4f, 40, 1, 1, 2.3f, 7, 0), 25, PrecipitationKind.Hail));
                    phases.Add(P("Back wall", StormPhaseKind.BackWall, 80, V(12, 1f, 45, .5f, .85f, 1.6f, 3, 0), V(7, .6f, 45, .15f, .55f, 1.3f, 1, 0), 20, PrecipitationKind.Hail));
                    phases.Add(P("Aftermath", StormPhaseKind.Aftermath, 120, V(3, .3f, 45, 0, .3f, .9f, 0, 0), V(2, .2f, 45, 0, .2f, .8f, 0, 0), 0, StormPowerEvent.Restore));
                    break;
                case StormType.IceStorm:
                    phases.Add(P("Cold calm", StormPhaseKind.Calm, 65, V(2, .2f, 200, 0, .45f, 1.1f, 0, 0), V(3, .3f, 200, 0, .6f, 1.2f, 0, 0), 20));
                    phases.Add(P("Freezing rain", StormPhaseKind.BuildUp, 130, V(4, .4f, 200, .2f, .8f, 1.5f, 0, 0), V(9, .8f, 205, .6f, .95f, 1.9f, 0, 0), 25, PrecipitationKind.Ice));
                    phases.Add(P("Ice peak", StormPhaseKind.Peak, 160, V(11, 1f, 210, .9f, 1, 2f, .3f, 0), V(13, 1.1f, 210, 1, 1, 2.1f, .5f, 0), 25, PrecipitationKind.Ice, StormPowerEvent.Out));
                    phases.Add(P("Clearing", StormPhaseKind.BackWall, 80, V(9, .8f, 215, .5f, .85f, 1.6f, 0, 0), V(4, .4f, 215, .1f, .5f, 1.2f, 0, 0), 20, PrecipitationKind.Ice));
                    phases.Add(P("Frozen aftermath", StormPhaseKind.Aftermath, 160, V(2, .2f, 215, 0, .3f, 1, 0, 0), V(1.5f, .1f, 215, 0, .2f, .9f, 0, 0), 0, StormPowerEvent.Restore));
                    break;
                case StormType.Flood:
                    phases.Add(P("Calm", StormPhaseKind.Calm, 60, V(3, .3f, 70, 0, .3f, 1, 0, 0), V(3, .3f, 70, .05f, .45f, 1.1f, 0, 0), 20));
                    phases.Add(P("Rain begins", StormPhaseKind.BuildUp, 150, V(4, .5f, 70, .2f, .6f, 1.4f, .3f, 0), V(9, .8f, 70, .65f, .9f, 1.8f, 1.5f, .6f), 25));
                    phases.Add(P("Flood peak", StormPhaseKind.Peak, 220, V(10, 1f, 65, .9f, 1, 2.1f, 2.5f, .6f), V(11, 1.1f, 65, 1, 1, 2.2f, 3, 2.6f), 30, StormPowerEvent.Out));
                    phases.Add(P("Easing", StormPhaseKind.BackWall, 100, V(8, .8f, 65, .5f, .85f, 1.6f, 1, 2.6f), V(4, .4f, 65, .1f, .5f, 1.2f, 0, 2.4f), 20));
                    phases.Add(P("Standing water", StormPhaseKind.Aftermath, 140, V(2, .2f, 65, 0, .3f, .9f, 0, 2.4f), V(1.5f, .1f, 65, 0, .2f, .8f, 0, 1.2f), 0, StormPowerEvent.Restore));
                    break;
                case StormType.Hurricane:
                    phases.Add(P("Preparation", StormPhaseKind.Calm, 90, V(3, .3f, 45, 0, .3f, 1, 0, 0), V(4, .4f, 45, 0, .4f, 1, 0, 0), 25));
                    phases.Add(P("Outer bands", StormPhaseKind.BuildUp, 160, V(5, .7f, 45, .1f, .6f, 1.3f, .5f, 0), V(24, 1.3f, 45, .6f, .95f, 1.8f, 2, .4f), 30));
                    phases.Add(P("Eyewall landfall", StormPhaseKind.Peak, 180, V(34, 1.8f, 40, 1, 1, 2.4f, 4, .6f), V(42, 2f, 40, 1, 1, 2.6f, 5, 1.8f), 25, StormPowerEvent.Out));
                    phases.Add(P("Eye", StormPhaseKind.Eye, 90, V(5, .3f, 40, 0, .08f, .35f, 0, 1.8f), V(4, .2f, 40, 0, .1f, .4f, 0, 1.8f), 30));
                    phases.Add(P("Back wall", StormPhaseKind.BackWall, 180, V(38, 1.9f, 220, 1, 1, 2.5f, 4, 2.2f), V(26, 1.5f, 220, .7f, .95f, 2, 2, 2.6f), 30));
                    phases.Add(P("Aftermath", StormPhaseKind.Aftermath, 160, V(8, .5f, 220, .05f, .5f, 1, 0, 2.6f), V(2, .2f, 220, 0, .25f, .85f, 0, 1f), 0, StormPowerEvent.Restore));
                    break;
                default:
                    phases.Add(P("Calm", StormPhaseKind.Calm, 60, StormValues.Calm, StormValues.Calm, 10));
                    break;
            }
        }

        public static StormTimeline Create(StormType type, int seed = 1234)
        {
            var t = ScriptableObject.CreateInstance<StormTimeline>();
            t.name = type + " storm";
            t.seed = seed;
            Fill(t, type);
            return t;
        }

        static StormValues V(float wind, float gust, float dir, float precip, float cover, float dens, float lightning, float water) =>
            new StormValues { windSpeed = wind, gustiness = gust, windDirectionDeg = dir, precipitation = precip, cloudCoverage = cover, cloudDensity = dens, lightningPerMinute = lightning, waterLevelM = water };

        static StormPhase P(string name, StormPhaseKind kind, float seconds, StormValues from, StormValues to, float crossfade,
            PrecipitationKind precip = PrecipitationKind.Rain, StormPowerEvent power = StormPowerEvent.Keep) =>
            new StormPhase { name = name, kind = kind, durationSeconds = seconds, from = from, to = to, crossfadeSeconds = crossfade, precipitationKind = precip, power = power };

        static StormPhase P(string name, StormPhaseKind kind, float seconds, StormValues from, StormValues to, float crossfade, StormPowerEvent power) =>
            P(name, kind, seconds, from, to, crossfade, PrecipitationKind.Rain, power);
    }
}
