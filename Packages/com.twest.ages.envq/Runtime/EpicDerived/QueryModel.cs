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
        [Tooltip("Which locations this context stands for: the querier, the current item, or a named context asset.")]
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
        [Tooltip("The number to use; a run parameter name can replace it.")]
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
        [Tooltip("The on or off value to use; a run parameter name can replace it.")]
        public bool value;
        [Tooltip("Run parameter name. When set, the run's parameter replaces the value (false if the run has none).")]
        public string param;

        public static implicit operator EnvqBool(bool v) => new EnvqBool { value = v };
    }

    [Serializable]
    public struct EnvqDirection
    {
        [Tooltip("Whether the direction comes from two points or from the forward direction of a rotation.")]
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
        [Tooltip("How points are projected or traced: not at all, onto the NavMesh, or against physics geometry.")]
        public EnvqTraceMode mode = EnvqTraceMode.None;
        [Tooltip("Shape of the trace: a line, box, sphere or capsule.")]
        public EnvqTraceShape shape = EnvqTraceShape.Line;
        [Tooltip("Physics layers the geometry traces hit.")]
        public LayerMask layers = Physics.DefaultRaycastLayers;
        [Tooltip("NavMesh area mask for navigation traces and projections. -1 = every area.")]
        public int navAreaMask = -1;
        [Tooltip("Distance in meters searched downward when projecting a point.")]
        [AgesUnit("m")] public float projectDown = 10.24f;
        [Tooltip("Distance in meters searched upward when projecting a point.")]
        [AgesUnit("m")] public float projectUp = 10.24f;
        [Tooltip("Half size along the trace (sphere and capsule radius).")]
        [AgesUnit("m")] public float extentX = 0.1f;
        [Tooltip("Half size in meters of the trace sideways.")]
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
        [Tooltip("How scores of items from this generator are normalized before they are combined.")]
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
        [Tooltip("Context the grid is centered on.")]
        public EnvqContext generateAround = EnvqContext.Querier;
        [Tooltip("Half of the grid's side.")] [EnvqUnit("m")] public EnvqFloat gridHalfSize = 5f;
        [Tooltip("Distance in meters between neighboring grid points; smaller makes more points.")]
        [EnvqUnit("m")] public EnvqFloat spaceBetween = 1f;
        [Tooltip("How the grid points are projected onto the NavMesh or geometry.")]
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
        [Tooltip("Context the rings are centered on.")]
        public EnvqContext center = EnvqContext.Querier;
        [Tooltip("Radius in meters of the innermost ring.")]
        [EnvqUnit("m")] public EnvqFloat innerRadius = 3f;
        [Tooltip("Radius in meters of the outermost ring.")]
        [EnvqUnit("m")] public EnvqFloat outerRadius = 10f;
        [Tooltip("Number of rings between the inner and outer radius.")]
        public EnvqFloat numberOfRings = 3f;
        [Tooltip("Place ring points by a fixed number per ring or by a fixed distance between them.")]
        public EnvqSpacing spacing = EnvqSpacing.ByNumberOfPoints;
        [Tooltip("Number of points on each ring, when spacing is by number of points.")]
        public EnvqFloat pointsPerRing = 8f;
        [Tooltip("Distance in meters between points on a ring, when spacing is by distance.")]
        [EnvqUnit("m")] public EnvqFloat spaceBetweenPoints = 0.5f;
        [Tooltip("Limit the points to an arc instead of a full circle.")]
        public bool defineArc;
        [Tooltip("Size of the arc in degrees; 360 is a full circle.")]
        [EnvqUnit("°")] public EnvqFloat arcAngle = 360f;
        [Tooltip("Direction the arc points toward, when the arc is limited.")]
        public EnvqDirection arcDirection = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints };
        [Tooltip("Offset ring points in a spiral instead of lining them up.")]
        public bool spiralPattern;
        [Tooltip("How the ring points are projected onto the NavMesh or geometry.")]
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
        [Tooltip("Context the circle is centered on.")]
        public EnvqContext circleCenter = EnvqContext.Querier;
        [Tooltip("Radius in meters of the circle.")]
        [EnvqUnit("m")] public EnvqFloat radius = 10f;
        [Tooltip("Place points by distance between them or by a fixed count.")]
        public EnvqSpacing spacing = EnvqSpacing.BySpaceBetween;
        [Tooltip("Distance in meters between points, when spacing is by distance.")]
        [EnvqUnit("m")] public EnvqFloat spaceBetween = 0.5f;
        [Tooltip("Number of points around the circle, when spacing is by count.")]
        public EnvqFloat numberOfPoints = 8f;
        [Tooltip("Limit the points to an arc instead of a full circle.")]
        public bool defineArc;
        [Tooltip("Size of the arc in degrees; 360 is a full circle.")]
        [EnvqUnit("°")] public EnvqFloat arcAngle = 360f;
        [Tooltip("Direction the arc points toward, when the arc is limited.")]
        public EnvqDirection arcDirection = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints };
        [Tooltip("Moves the circle center along up.")] [EnvqUnit("m")] public EnvqFloat centerHeightOffset = 0f;
        [Tooltip("Rotates the arc's direction by this many degrees.")]
        [EnvqUnit("°")] public EnvqFloat arcDirectionOffset = 0f;
        [Tooltip("Ignore the context's own entities when placing points.")]
        public bool ignoreContextEntities;
        [Tooltip("How the point is walked out from the center: along the NavMesh, by physics sweep, or not at all.")]
        public EnvqTraceData trace = new EnvqTraceData { mode = EnvqTraceMode.Navigation };
        [Tooltip("How the circle points are projected onto the NavMesh or geometry.")]
        public EnvqTraceData projection = new EnvqTraceData();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_ON_CIRCLE;
        public override EnvqContext Center => circleCenter;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class ConeGenerator : EnvqGenerator
    {
        [Tooltip("Context the cone is built around.")]
        public EnvqContext centerActor = EnvqContext.Querier;
        [Tooltip("Distance in meters between points along the cone's center line.")]
        [EnvqUnit("m")] public EnvqFloat alignedPointsDistance = 1f;
        [Tooltip("Full opening angle of the cone in degrees.")]
        [EnvqUnit("°")] public EnvqFloat coneAngle = 90f;
        [Tooltip("Angle in degrees between lines of points; smaller makes more points.")]
        [EnvqUnit("°")] public EnvqFloat angleStep = 10f;
        [Tooltip("Length of the cone in meters.")]
        [EnvqUnit("m")] public EnvqFloat range = 10f;
        [Tooltip("Also add a point at the context's own location.")]
        public bool includeContextLocation;
        [Tooltip("How the cone points are projected onto the NavMesh or geometry.")]
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CONE;
        public override EnvqContext Center => centerActor;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class CurrentLocationGenerator : EnvqGenerator
    {
        [Tooltip("Context whose current location becomes the item.")]
        public EnvqContext queryContext = EnvqContext.Querier;
        [Tooltip("How the location is projected onto the NavMesh or geometry.")]
        public EnvqTraceData projection = EnvqTraceData.Projection();

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CURRENT_LOCATION;
        public override EnvqContext Center => queryContext;
        public override EnvqTraceData Projection => projection;
    }

    [Serializable]
    public sealed class PathingGridGenerator : EnvqGenerator
    {
        [Tooltip("Context the grid is centered on.")]
        public EnvqContext generateAround = EnvqContext.Querier;
        [Tooltip("Half of the grid's side in meters; larger covers more area.")]
        [EnvqUnit("m")] public EnvqFloat gridHalfSize = 10f;
        [Tooltip("Distance in meters between neighboring grid points; smaller makes more points.")]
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
        [Tooltip("Context the entity search is centered on.")]
        public EnvqContext searchCenter = EnvqContext.Querier;
        [Tooltip("Only entities with this category (see Query Entity), as a tag name. Empty = every entity.")]
        [AgesTag] public string category;
        [Tooltip("Only entities within the search radius count.")]
        public EnvqBool onlyWithinRadius = true;
        [Tooltip("Search radius in meters, used when the radius limit is on.")]
        [EnvqUnit("m")] public EnvqFloat searchRadius = 5f;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_ENTITIES;
        public override EnvqItemType ItemType => EnvqItemType.Entity;
        public override EnvqContext Center => searchCenter;
    }

    [Serializable]
    public sealed class PerceivedGenerator : EnvqGenerator
    {
        [Tooltip("Context whose perception is read to find entities.")]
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
        [Tooltip("Generators whose items are combined into one result.")]
        [SerializeReference] public List<EnvqGenerator> children = new List<EnvqGenerator>();
        [Tooltip("Allow children that make different item types. The items then take Item type.")]
        public bool allowMixedTypes;
        [Tooltip("Item type given to every item when mixed types are allowed.")]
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
        [Tooltip("Context whose locations or entities become the items.")]
        public EnvqContext context = EnvqContext.Querier;
        [Tooltip("Kind of item the context produces, such as a point or an entity.")]
        public EnvqItemType itemType = EnvqItemType.Point;

        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_GEN_CONTEXT_ITEMS;
        public override EnvqItemType ItemType => itemType;
        public override EnvqContext Center => context;
    }

    // ---- tests ----------------------------------------------------------------

    [Serializable]
    public abstract class EnvqTest
    {
        [Tooltip("Turn the test on or off without removing it.")]
        public bool enabled = true;
        [Tooltip("Whether the test filters items out, scores them, or does both.")]
        public EnvqTestPurpose purpose = EnvqTestPurpose.FilterAndScore;
        [Tooltip("How the filter judges values: below a minimum, above a maximum, in a range, or matching a bool.")]
        public EnvqFilterType filterType = EnvqFilterType.Range;
        [Tooltip("Rough cost of the test, so cheaper tests run first.")]
        public EnvqCost cost = EnvqCost.Default;
        [Tooltip("Value a bool test must match for an item to pass.")]
        public EnvqBool boolValue = true;
        [Tooltip("Filter: values below this fail.")] public EnvqFloat floatMin = 0f;
        [Tooltip("Filter: values above this fail.")] public EnvqFloat floatMax = 0f;
        [Tooltip("Curve that turns the test value into a score: linear, square, inverse, square root or constant.")]
        public EnvqScoreEquation scoringEquation = EnvqScoreEquation.Linear;
        [Tooltip("Negative values prefer smaller results.")] public EnvqFloat scoringFactor = 1f;
        [Tooltip("How the lowest value is limited before scoring: not at all, to a set value, or to the filter minimum.")]
        public EnvqClamping clampMinType = EnvqClamping.None;
        [Tooltip("How the highest value is limited before scoring: not at all, to a set value, or to the filter maximum.")]
        public EnvqClamping clampMaxType = EnvqClamping.None;
        [Tooltip("Lowest value used for scoring, when the minimum is clamped to a specified value.")]
        public EnvqFloat clampMin = 0f;
        [Tooltip("Highest value used for scoring, when the maximum is clamped to a specified value.")]
        public EnvqFloat clampMax = 0f;
        [Tooltip("Whether scores are scaled against fixed limits or against the best and worst values in this run.")]
        public EnvqNormalization normalizationType = EnvqNormalization.Absolute;
        [Tooltip("Score by distance from a reference value instead of by the value itself.")]
        public bool defineReferenceValue;
        [Tooltip("Score the distance from this value instead of the value itself.")] public EnvqFloat referenceValue = 0f;
        [Tooltip("When a test has several contexts: whether all must pass or any one is enough.")]
        public EnvqContextFilter multipleContextFilter = EnvqContextFilter.AllPass;
        [Tooltip("When a test has several contexts: how their scores combine.")]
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
        [Tooltip("Which distance to measure: 3D, flat 2D, height, or absolute height.")]
        public EnvqDistanceMode mode = EnvqDistanceMode.Distance3D;
        [Tooltip("Context the distance is measured to.")]
        public EnvqContext distanceTo = EnvqContext.Querier;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_DISTANCE;
    }

    [Serializable]
    public sealed class DotTest : EnvqTest
    {
        [Tooltip("Which dot product to use: 3D or flat 2D.")]
        public EnvqDotMode mode = EnvqDotMode.Dot3D;
        [Tooltip("First line of the comparison.")]
        public EnvqDirection lineA = new EnvqDirection { mode = EnvqDirectionMode.Rotation };
        [Tooltip("Second line of the comparison.")]
        public EnvqDirection lineB = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints, to = EnvqContext.Item };
        [Tooltip("Use the absolute value of the dot product, so opposite directions score the same.")]
        public bool absoluteValue;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_DOT;
    }

    [Serializable]
    public sealed class TraceTest : EnvqTest
    {
        [Tooltip("Context the trace is made to or from.")]
        public EnvqContext context = EnvqContext.Querier;
        [Tooltip("How the trace is performed and which layers it hits.")]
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
        [Tooltip("Shape of the volume that is checked for overlaps.")]
        public EnvqOverlapShape shape = EnvqOverlapShape.Box;
        [Tooltip("Half size in meters of the overlap shape along X, or its radius.")]
        [AgesUnit("m")] public float extentX = 0.1f;
        [Tooltip("Half size in meters of the overlap shape along Y, or half height.")]
        [AgesUnit("m")] public float extentY = 0.1f;
        [Tooltip("Half size in meters of the overlap shape along Z.")]
        [AgesUnit("m")] public float extentZ = 0.1f;
        [Tooltip("Offset in meters of the overlap shape from the item.")]
        public Vector3 shapeOffset;
        [Tooltip("Layers whose colliders count as overlaps.")]
        public LayerMask layers = Physics.DefaultRaycastLayers;
        [Tooltip("Ignore trigger colliders.")] public bool onlyBlockingHits = true;
        [Tooltip("Ignore the entity that runs the query.")]
        public bool skipQuerier;
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_OVERLAP;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public sealed class ProjectTest : EnvqTest
    {
        [Tooltip("How items are projected onto the NavMesh or geometry.")]
        public EnvqTraceData projection = EnvqTraceData.Projection();
        public override int Kind => AgesEnvqDefsH.AGES_ENVQ_TEST_PROJECT;
        public override bool IsBoolTest => true;
    }

    [Serializable]
    public class PathfindingTest : EnvqTest
    {
        [Tooltip("What the path test measures: whether a path exists, its cost or its length.")]
        public EnvqPathMode mode = EnvqPathMode.PathExists;
        [Tooltip("Context the path starts or ends at.")]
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
        [Tooltip("Items must have every one of these tags.")]
        [AgesTag] public List<string> requireAll = new List<string>();
        [Tooltip("Items must have at least one of these tags.")]
        [AgesTag] public List<string> requireAny = new List<string>();
        [Tooltip("Items must have none of these tags.")]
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
        [Tooltip("Option name shown in the editor.")]
        public string name = "Option";
        [Tooltip("Generator that produces the items for this option.")]
        [SerializeReference] public EnvqGenerator generator;
        [Tooltip("Tests that filter and score the generated items.")]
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
