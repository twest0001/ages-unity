// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h (enums, FEnvDirection,
//           FEnvTraceData, FEnvOverlapData), EnvQueryTest.h (test settings), Generators/*.h and Tests/*.h;
//           Private/EnvironmentQuery/EnvQueryTest.cpp, EnvQueryTypes.cpp, EnvQueryGenerator*.cpp,
//           Generators/*.cpp and Tests/*.cpp (constructor defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The authoring form of a query: generators and tests with the 5.9 settings and
// defaults. Distances are authored in metres (5.9 defaults in centimetres divided
// by 100), angles in degrees; CookContext converts angles to radians.
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Envq
{
    public enum EnvqRunMode { SingleBest = 0, RandomBest5Percent = 1, RandomBest25Percent = 2, AllMatching = 3 }
    public enum EnvqResultNormalization { Default = 0, Normalized = 1, Unaltered = 2 }
    public enum EnvqTestPurpose { Filter = 0, Score = 1, FilterAndScore = 2 }
    public enum EnvqFilterType { Minimum = 0, Maximum = 1, Range = 2, Match = 3 }
    public enum EnvqScoreEquation { Linear = 0, Square = 1, InverseLinear = 2, SquareRoot = 3, Constant = 4 }
    public enum EnvqCost { Default = -1, Low = 0, Medium = 1, High = 2 }
    public enum EnvqContextFilter { AllPass = 0, AnyPass = 1 }
    public enum EnvqContextScore { Average = 0, Minimum = 1, Maximum = 2, Multiply = 3 }
    public enum EnvqClamping { None = 0, Specified = 1, FilterThreshold = 2 }
    public enum EnvqNormalization { Absolute = 0, Relative = 1 }
    public enum EnvqTraceMode { None = 0, Navigation = 1, GeometryByChannel = 2, NavigationOverLedges = 4 }
    public enum EnvqTraceShape { Line = 0, Box = 1, Sphere = 2, Capsule = 3 }
    public enum EnvqOverlapShape { Box = 0, Sphere = 1, Capsule = 2 }
    public enum EnvqDirectionMode { TwoPoints = 0, Rotation = 1 }
    public enum EnvqSpacing { BySpaceBetween = 0, ByNumberOfPoints = 1 }
    public enum EnvqDistanceMode { Distance3D = 0, Distance2D = 1, Height = 2, AbsoluteHeight = 3 }
    public enum EnvqDotMode { Dot3D = 0, Dot2D = 1 }
    public enum EnvqPathMode { PathExists = 0, PathCost = 1, PathLength = 2 }
    public enum EnvqItemType { Point = 0, OrientedPoint = 1, Entity = 2 }

    public enum EnvqContextKind { Querier, Item, Named }

    /// <summary>A set of locations a generator or test reads: the querier, the current item, or a named host context.</summary>
    [Serializable]
    public struct EnvqContext
    {
        public EnvqContextKind kind;
        [Tooltip("The context asset when Kind is Named.")]
        public AgesQueryContext context;

        public static EnvqContext Querier => new EnvqContext { kind = EnvqContextKind.Querier };
        public static EnvqContext Item => new EnvqContext { kind = EnvqContextKind.Item };
        public static EnvqContext Named(AgesQueryContext c) => new EnvqContext { kind = EnvqContextKind.Named, context = c };
    }

    /// <summary>A number, or the value of a named run parameter. A missing parameter reads as 0.</summary>
    [Serializable]
    public struct EnvqFloat
    {
        public float value;
        [Tooltip("Run parameter name. When set, the run's parameter replaces the value (0 if the run has none).")]
        public string param;

        public static implicit operator EnvqFloat(float v) => new EnvqFloat { value = v };
        public static EnvqFloat Param(string name) => new EnvqFloat { param = name };
    }

    /// <summary>A bool, or a named run parameter (true when it is above 0).</summary>
    [Serializable]
    public struct EnvqBool
    {
        public bool value;
        [Tooltip("Run parameter name. When set, the run's parameter replaces the value (false if the run has none).")]
        public string param;

        public static implicit operator EnvqBool(bool v) => new EnvqBool { value = v };
    }

    [Serializable]
    public struct EnvqDirection
    {
        public EnvqDirectionMode mode;
        [Tooltip("Two points: start of the direction.")]
        public EnvqContext from;
        [Tooltip("Two points: end of the direction.")]
        public EnvqContext to;
        [Tooltip("Rotation: the forward direction of this context's rotation.")]
        public EnvqContext rotation;
    }

    /// <summary>Projection and trace settings (5.9 FEnvTraceData).</summary>
    [Serializable]
    public sealed class EnvqTraceData
    {
        public EnvqTraceMode mode = EnvqTraceMode.None;
        public EnvqTraceShape shape = EnvqTraceShape.Line;
        [Tooltip("Physics layers the geometry traces hit.")]
        public LayerMask layers = Physics.DefaultRaycastLayers;
        [Tooltip("NavMesh area mask for navigation traces and projections. -1 = every area.")]
        public int navAreaMask = -1;
        [AgesUnit("m")] public float projectDown = 10.24f;
        [AgesUnit("m")] public float projectUp = 10.24f;
        [Tooltip("Half size along the trace (sphere and capsule radius).")]
        [AgesUnit("m")] public float extentX = 0.1f;
        [AgesUnit("m")] public float extentY = 0.1f;
        [Tooltip("Half size along up (capsule half height).")]
        [AgesUnit("m")] public float extentZ = 0.1f;
        [Tooltip("Added along up to every projected point.")]
        [AgesUnit("m")] public float postProjectionVerticalOffset;

        public static EnvqTraceData Projection(EnvqTraceMode mode = EnvqTraceMode.Navigation, float extentX = 0f) =>
            new EnvqTraceData { mode = mode, extentX = extentX };

        public static EnvqTraceData Geometry() => new EnvqTraceData { mode = EnvqTraceMode.GeometryByChannel };
    }

    // ---- generators ----------------------------------------------------------

    [Serializable]
    public abstract class EnvqGenerator
    {
        [Tooltip("Run the filter tests first and then by cost, so expensive tests see fewer items.")]
        public bool autoSortTests = true;
        public EnvqResultNormalization normalization = EnvqResultNormalization.Default;

        public abstract int Kind { get; }
        public virtual EnvqItemType ItemType => EnvqItemType.Point;
        /// <summary>The context the generator is built around, for gizmos and validation.</summary>
        public virtual EnvqContext Center => EnvqContext.Querier;
        /// <summary>Projection settings, when this generator projects its points.</summary>
        public virtual EnvqTraceData Projection => null;

        public virtual IEnumerable<string> Problems()
        {
            yield break;
        }
    }

    [Serializable]
    public sealed class SimpleGridGenerator : EnvqGenerator
    {
        public EnvqContext generateAround = EnvqContext.Querier;
        [Tooltip("Half of the grid's side.")] [EnvqUnit("m")] public EnvqFloat gridHalfSize = 5f;
        [EnvqUnit("m")] public EnvqFloat spaceBetween = 1f;
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_SIMPLE_GRID;
        public override EnvqContext Center => generateAround;
        public override EnvqTraceData Projection => projection;

        public override IEnumerable<string> Problems()
        {
            if (spaceBetween.value <= 0f && string.IsNullOrEmpty(spaceBetween.param))
                yield return "Space between is 0: the grid makes no items.";
        }
    }

    [Serializable]
    public sealed class DonutGenerator : EnvqGenerator
    {
        public EnvqContext center = EnvqContext.Querier;
        [EnvqUnit("m")] public EnvqFloat innerRadius = 3f;
        [EnvqUnit("m")] public EnvqFloat outerRadius = 10f;
        public EnvqFloat numberOfRings = 3f;
        public EnvqSpacing spacing = EnvqSpacing.ByNumberOfPoints;
        public EnvqFloat pointsPerRing = 8f;
        [EnvqUnit("m")] public EnvqFloat spaceBetweenPoints = 0.5f;
        public bool defineArc;
        [EnvqUnit("°")] public EnvqFloat arcAngle = 360f;
        public EnvqDirection arcDirection = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints };
        public bool spiralPattern;
        public EnvqTraceData projection = new EnvqTraceData();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_DONUT;
        public override EnvqContext Center => center;
        public override EnvqTraceData Projection => projection;

        public override IEnumerable<string> Problems()
        {
            if (outerRadius.value < innerRadius.value) yield return "Outer radius is below the inner radius.";
        }
    }

    [Serializable]
    public sealed class OnCircleGenerator : EnvqGenerator
    {
        public EnvqContext circleCenter = EnvqContext.Querier;
        [EnvqUnit("m")] public EnvqFloat radius = 10f;
        public EnvqSpacing spacing = EnvqSpacing.BySpaceBetween;
        [EnvqUnit("m")] public EnvqFloat spaceBetween = 0.5f;
        public EnvqFloat numberOfPoints = 8f;
        public bool defineArc;
        [EnvqUnit("°")] public EnvqFloat arcAngle = 360f;
        public EnvqDirection arcDirection = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints };
        [Tooltip("Moves the circle centre along up.")] [EnvqUnit("m")] public EnvqFloat centerHeightOffset = 0f;
        [EnvqUnit("°")] public EnvqFloat arcDirectionOffset = 0f;
        public bool ignoreContextEntities;
        [Tooltip("How the point is walked out from the centre: along the NavMesh, by physics sweep, or not at all.")]
        public EnvqTraceData trace = new EnvqTraceData { mode = EnvqTraceMode.Navigation };
        public EnvqTraceData projection = new EnvqTraceData();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_ON_CIRCLE;
        public override EnvqContext Center => circleCenter;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class ConeGenerator : EnvqGenerator
    {
        public EnvqContext centerActor = EnvqContext.Querier;
        [EnvqUnit("m")] public EnvqFloat alignedPointsDistance = 1f;
        [EnvqUnit("°")] public EnvqFloat coneAngle = 90f;
        [EnvqUnit("°")] public EnvqFloat angleStep = 10f;
        [EnvqUnit("m")] public EnvqFloat range = 10f;
        public bool includeContextLocation;
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CONE;
        public override EnvqContext Center => centerActor;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class CurrentLocationGenerator : EnvqGenerator
    {
        public EnvqContext queryContext = EnvqContext.Querier;
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CURRENT_LOCATION;
        public override EnvqContext Center => queryContext;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class PathingGridGenerator : EnvqGenerator
    {
        public EnvqContext generateAround = EnvqContext.Querier;
        [EnvqUnit("m")] public EnvqFloat gridHalfSize = 10f;
        [EnvqUnit("m")] public EnvqFloat spaceBetween = 1f;
        [Tooltip("Path from the context to the item (else from the item to the context).")]
        public EnvqBool pathToItem = true;
        [Tooltip("Points whose path is longer than the grid half size times this are dropped.")]
        public EnvqFloat scanRangeMultiplier = 1.5f;
        [Tooltip("NavMesh projection of the grid points. Pathing grids always use navigation.")]
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_PATHING_GRID;
        public override EnvqContext Center => generateAround;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class EntitiesGenerator : EnvqGenerator
    {
        public EnvqContext searchCenter = EnvqContext.Querier;
        [Tooltip("Only entities with this category (see Query Entity), as a tag name. Empty = every entity.")]
        [AgesTag] public string category;
        public EnvqBool onlyWithinRadius = true;
        [EnvqUnit("m")] public EnvqFloat searchRadius = 5f;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_ENTITIES;
        public override EnvqItemType ItemType => EnvqItemType.Entity;
        public override EnvqContext Center => searchCenter;
    }

    [Serializable]
    public sealed class PerceivedGenerator : EnvqGenerator
    {
        public EnvqContext listenerContext = EnvqContext.Querier;
        [Tooltip("The sense that must have perceived the entity. Any = every sense.")]
        public EnvqSenseFilter sense = EnvqSenseFilter.Any;
        [Tooltip("Include entities the listener remembers, not only those it senses now.")]
        public bool includeKnownEntities = true;
        [Tooltip("0 or less = any distance.")] [EnvqUnit("m")] public EnvqFloat searchRadius = -1f;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_PERCEIVED;
        public override EnvqItemType ItemType => EnvqItemType.Entity;
        public override EnvqContext Center => listenerContext;
    }

    [Serializable]
    public sealed class CompositeGenerator : EnvqGenerator
    {
        [SerializeReference] public List<EnvqGenerator> children = new List<EnvqGenerator>();
        [Tooltip("Allow children that make different item types. The items then take Item type.")]
        public bool allowMixedTypes;
        public EnvqItemType mixedItemType = EnvqItemType.Point;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_COMPOSITE;

        public override EnvqItemType ItemType =>
            allowMixedTypes || children.Count == 0 || children[0] == null ? mixedItemType : children[0].ItemType;

        public override IEnumerable<string> Problems()
        {
            if (children.Count == 0) yield return "The composite has no generators.";
            for (int i = 0; i < children.Count; i++)
            {
                if (children[i] == null) { yield return "A composite child is missing its type."; yield break; }
                if (!allowMixedTypes && children[0] != null && children[i].ItemType != children[0].ItemType)
                    yield return "The composite's generators make different item types: turn on Allow mixed types.";
            }
        }
    }

    [Serializable]
    public sealed class ContextItemsGenerator : EnvqGenerator
    {
        public EnvqContext context = EnvqContext.Querier;
        public EnvqItemType itemType = EnvqItemType.Point;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CONTEXT_ITEMS;
        public override EnvqItemType ItemType => itemType;
        public override EnvqContext Center => context;
    }

    // ---- tests ----------------------------------------------------------------

    [Serializable]
    public abstract class EnvqTest
    {
        public bool enabled = true;
        public EnvqTestPurpose purpose = EnvqTestPurpose.FilterAndScore;
        public EnvqFilterType filterType = EnvqFilterType.Range;
        public EnvqCost cost = EnvqCost.Default;
        public EnvqBool boolValue = true;
        [Tooltip("Filter: values below this fail.")] public EnvqFloat floatMin = 0f;
        [Tooltip("Filter: values above this fail.")] public EnvqFloat floatMax = 0f;
        public EnvqScoreEquation scoringEquation = EnvqScoreEquation.Linear;
        [Tooltip("Negative values prefer smaller results.")] public EnvqFloat scoringFactor = 1f;
        public EnvqClamping clampMinType = EnvqClamping.None;
        public EnvqClamping clampMaxType = EnvqClamping.None;
        public EnvqFloat clampMin = 0f;
        public EnvqFloat clampMax = 0f;
        public EnvqNormalization normalizationType = EnvqNormalization.Absolute;
        public bool defineReferenceValue;
        [Tooltip("Score the distance from this value instead of the value itself.")] public EnvqFloat referenceValue = 0f;
        public EnvqContextFilter multipleContextFilter = EnvqContextFilter.AllPass;
        public EnvqContextScore multipleContextScore = EnvqContextScore.Average;

        public abstract int Kind { get; }
        /// <summary>5.9 SetWorkOnFloatValues(false): filters by Bool value, scores 0 or 1.</summary>
        public virtual bool IsBoolTest => false;
        /// <summary>Item types the test accepts; null = every type.</summary>
        public virtual EnvqItemType[] ItemTypes => null;

        public virtual IEnumerable<string> Problems()
        {
            if (!IsBoolTest && purpose != EnvqTestPurpose.Score && filterType == EnvqFilterType.Match)
                yield return "Match filters only fit bool tests: pick Minimum, Maximum or Range.";
            if (!IsBoolTest && purpose != EnvqTestPurpose.Score && filterType == EnvqFilterType.Range &&
                floatMax.value < floatMin.value && string.IsNullOrEmpty(floatMax.param))
                yield return "The filter range is empty (max below min): every item fails.";
        }
    }

    [Serializable]
    public sealed class DistanceTest : EnvqTest
    {
        public EnvqDistanceMode mode = EnvqDistanceMode.Distance3D;
        public EnvqContext distanceTo = EnvqContext.Querier;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_DISTANCE;
    }

    [Serializable]
    public sealed class DotTest : EnvqTest
    {
        public EnvqDotMode mode = EnvqDotMode.Dot3D;
        public EnvqDirection lineA = new EnvqDirection { mode = EnvqDirectionMode.Rotation };
        public EnvqDirection lineB = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints, to = EnvqContext.Item };
        public bool absoluteValue;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_DOT;
    }

    [Serializable]
    public sealed class TraceTest : EnvqTest
    {
        public EnvqContext context = EnvqContext.Querier;
        public EnvqTraceData trace = EnvqTraceData.Geometry();
        [Tooltip("Trace from the context to the item (else from the item to the context).")]
        public EnvqBool traceFromContext = false;
        [EnvqUnit("m")] public EnvqFloat itemHeightOffset = 0f;
        [EnvqUnit("m")] public EnvqFloat contextHeightOffset = 0f;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_TRACE;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public sealed class OverlapTest : EnvqTest
    {
        public EnvqOverlapShape shape = EnvqOverlapShape.Box;
        [AgesUnit("m")] public float extentX = 0.1f;
        [AgesUnit("m")] public float extentY = 0.1f;
        [AgesUnit("m")] public float extentZ = 0.1f;
        public Vector3 shapeOffset;
        public LayerMask layers = Physics.DefaultRaycastLayers;
        [Tooltip("Ignore trigger colliders.")] public bool onlyBlockingHits = true;
        public bool skipQuerier;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_OVERLAP;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public sealed class ProjectTest : EnvqTest
    {
        public EnvqTraceData projection = EnvqTraceData.Projection();
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_PROJECT;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public class PathfindingTest : EnvqTest
    {
        public EnvqPathMode mode = EnvqPathMode.PathExists;
        public EnvqContext context = EnvqContext.Querier;
        [Tooltip("Path from the context to the item (else from the item to the context).")]
        public EnvqBool pathFromContext = true;
        [Tooltip("Items without a path fail, whatever the filter says.")]
        public EnvqBool skipUnreachable = true;
        [Tooltip("NavMesh area mask. -1 = every area.")] public int navAreaMask = -1;

        public PathfindingTest()
        {
            floatMin = 10f;
            floatMax = 10f;
        }

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_PATHFINDING;
        public override bool IsBoolTest => mode == EnvqPathMode.PathExists;
    }

    [Serializable]
    public sealed class PathfindingBatchTest : PathfindingTest
    {
        [Tooltip("The path search stops at the filter's max times this.")]
        public EnvqFloat scanRangeMultiplier = 1.5f;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_PATHFINDING_BATCH;
    }

    [Serializable]
    public sealed class VolumeTest : EnvqTest
    {
        [Tooltip("Name of a Query Volume Set in the scene.")] public string volumeSet = "Volumes";
        [Tooltip("Test the exact shapes, not their bounds.")] public bool complexVolumeTest;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_VOLUME;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public sealed class TagsTest : EnvqTest
    {
        [AgesTag] public List<string> requireAll = new List<string>();
        [AgesTag] public List<string> requireAny = new List<string>();
        [AgesTag] public List<string> requireNone = new List<string>();
        [Tooltip("Items without tags fail instead of being skipped.")] public bool rejectIncompatibleItems;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_TAGS;
        public override bool IsBoolTest => true;
        public override EnvqItemType[] ItemTypes => new[] { EnvqItemType.Entity };

        public TagsTest() => filterType = EnvqFilterType.Match;

        public override IEnumerable<string> Problems()
        {
            if (requireAll.Count == 0 && requireAny.Count == 0 && requireNone.Count == 0)
                yield return "The tag query is empty: it matches nothing.";
        }
    }

    [Serializable]
    public sealed class HostTest : EnvqTest
    {
        [Tooltip("The host test asset that computes a value for each item.")]
        public AgesHostTest test;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_HOST;
        public override bool IsBoolTest => test != null && test.ReturnsBool;

        public override IEnumerable<string> Problems()
        {
            if (test == null) yield return "Assign a host test asset.";
        }
    }

    /// <summary>The sense filter of a perceived generator.</summary>
    public enum EnvqSenseFilter { Any = -1, Sight = 0, Hearing = 1, Touch = 2, Damage = 3, Team = 4, Prediction = 5, Host = 6 }

    /// <summary>One option: a generator plus the tests that filter and score its items.</summary>
    [Serializable]
    public sealed class EnvqOption
    {
        public string name = "Option";
        [SerializeReference] public EnvqGenerator generator;
        [SerializeReference] public List<EnvqTest> tests = new List<EnvqTest>();

        public EnvqOption() { }

        public EnvqOption(string name, EnvqGenerator generator, params EnvqTest[] tests)
        {
            this.name = name;
            this.generator = generator;
            this.tests = new List<EnvqTest>(tests);
        }
    }
}
