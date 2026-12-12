// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Envq;
using UnityEngine;

namespace Ages.Samples.EnvQueries
{
    /// <summary>The sample's queries, built in code so that each setting is readable here.</summary>
    public static class SampleQueries
    {
        /// <summary>A spot near the querier that the threat cannot see.</summary>
        public static AgesEnvQuery Cover(AgesQueryContext threat)
        {
            var donut = new DonutGenerator
            {
                innerRadius = 2f,
                outerRadius = 12f,
                numberOfRings = 5f,
                pointsPerRing = 24f,
                projection = EnvqTraceData.Projection(),
            };
            // Hidden: the line from the item to the threat is blocked.
            var hidden = new TraceTest
            {
                purpose = EnvqTestPurpose.Filter,
                context = EnvqContext.Named(threat),
                itemHeightOffset = 1f,
                contextHeightOffset = 1.5f,
            };
            var near = new DistanceTest
            {
                purpose = EnvqTestPurpose.Score,
                scoringEquation = EnvqScoreEquation.InverseLinear,
            };
            var facing = new DotTest
            {
                purpose = EnvqTestPurpose.Score,
                lineA = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints, from = EnvqContext.Querier, to = EnvqContext.Item },
                lineB = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints, from = EnvqContext.Querier, to = EnvqContext.Named(threat) },
                scoringFactor = -0.25f,
            };
            return Make("Sample Cover", new EnvqOption("Hidden spot", donut, hidden, near, facing));
        }

        /// <summary>A reachable point far from the threat.</summary>
        public static AgesEnvQuery Flee(AgesQueryContext threat)
        {
            var grid = new PathingGridGenerator { gridHalfSize = 10f, spaceBetween = 2f };
            var reachable = new PathfindingTest { purpose = EnvqTestPurpose.Filter, mode = EnvqPathMode.PathLength };
            reachable.filterType = EnvqFilterType.Maximum;
            reachable.floatMax = 20f;
            var away = new DistanceTest { purpose = EnvqTestPurpose.Score, distanceTo = EnvqContext.Named(threat) };
            return Make("Sample Flee", new EnvqOption("Away from the threat", grid, reachable, away));
        }

        static AgesEnvQuery Make(string name, params EnvqOption[] options)
        {
            var q = ScriptableObject.CreateInstance<AgesEnvQuery>();
            q.name = name;
            q.options.AddRange(options);
            return q;
        }

        public static AgesQueryContext Context(string name)
        {
            var c = ScriptableObject.CreateInstance<AgesQueryContext>();
            c.name = name;
            return c;
        }

        public static AgesSenseSettings Senses(float maxAge, bool forget)
        {
            var s = ScriptableObject.CreateInstance<AgesSenseSettings>();
            s.name = "Sample Senses";
            s.forgetStale = forget;
            s.sight.maxAge = maxAge;
            s.hearing.maxAge = maxAge;
            s.team.maxAge = maxAge;
            return s;
        }
    }
}
