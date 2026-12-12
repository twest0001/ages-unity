// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/VehicleUtility.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/vehicle_utility.hpp"

#include <cstdio>

namespace ages {
namespace vehicle {

float NormalisedGraph::GetValue(float InX, float MaxX, float MaxY) const
{
    // AGES: guards for an empty graph and a negative or NaN x, which the source
    // would read out of bounds.
    if (Graph.Num() == 0) return 0.0f;
    if (!(InX >= 0.0f)) InX = 0.0f;

    const float Step = MaxX / static_cast<float>(Graph.Num() - 1);
    const float Position = InX / Step;
    const int32_t StartIndex =
        Position >= static_cast<float>(Graph.Num() - 1) ? Graph.Num() - 1 : static_cast<int32_t>(Position);
    const float NormalisedRamp = (InX - static_cast<float>(StartIndex) * Step) / Step;

    float NormYValue = 0.0f;
    if (StartIndex >= Graph.Num() - 1) {
        NormYValue = Graph[Graph.Num() - 1];
    } else {
        NormYValue = Graph[StartIndex] * (1.f - NormalisedRamp) + Graph[StartIndex + 1] * NormalisedRamp;
    }
    return NormYValue * MaxY;
}

void Graph::Empty()
{
    Points.Empty();
    BoundsX = Vec2(kMaxFloat, -kMaxFloat);
    BoundsY = Vec2(kMaxFloat, -kMaxFloat);
}

void Graph::Add(const Vec2& Value)
{
    // AGES: a point past capacity is dropped (counted by Dropped()).
    if (!Points.Add(Value)) return;

    if (Value.X < BoundsX.X) BoundsX.X = Value.X;
    if (Value.X > BoundsX.Y) BoundsX.Y = Value.X;
    // AGES: kept as in 5.9: the Y bounds are updated from X.
    if (Value.X < BoundsY.X) BoundsY.X = Value.X;
    if (Value.X > BoundsY.Y) BoundsY.Y = Value.X;
}

float Graph::EvaluateY(float InX) const
{
    float Result = 0.0f;

    if (!Points.IsEmpty()) {
        // NaN fails every bounds test below
        if (!is_finite(InX)) {
            return Points[0].Y;
        }

        const float RangeX = BoundsX.Y - BoundsX.X;
        const float Step = RangeX / static_cast<float>(Points.Num() - 1);
        const float Start = (InX - BoundsX.X) / Step;

        if (InX <= BoundsX.X || Start < 0.f) {
            return Points[0].Y;
        } else if (InX >= BoundsX.Y) {
            return Points[Points.Num() - 1].Y;
        }

        const int32_t StartIndex = static_cast<int32_t>(Start);
        if (StartIndex >= Points.Num() - 1) {
            return Points[Points.Num() - 1].Y;
        }

        const float NormalisedRamp = (InX - Points[StartIndex].X) / Step;
        Result = Points[StartIndex].Y * (1.f - NormalisedRamp) + Points[StartIndex + 1].Y * NormalisedRamp;
    }
    return Result;
}

float VehicleUtility::TurnRadiusFromThreePoints(const SimVec3& PtA, const SimVec3& PtB, const SimVec3& PtC)
{
    float Radius = 0.f;

    const SimVec3 VecA = PtB - PtA;
    const SimVec3 VecB = PtC - PtB;
    const SimVec3 VecC = PtA - PtC;

    // cosine of the angle between VecB and VecC in the X/Y plane
    SimVec3 FlatB = vec3(VecB.x, VecB.y, 0.f);
    SimVec3 FlatC = vec3(VecC.x, VecC.y, 0.f);
    normalize(FlatB);
    normalize(FlatC);
    const float Alpha = acos(dot(FlatB, FlatC));

    const float A = size(VecA);
    const float B = size(VecB);
    const float C = size(VecC);

    const float K = 0.5f * B * C * sin(Alpha);
    if (K > kSmallNumber) {
        Radius = (A * B * C) / (4.0f * K);
    }
    return Radius;
}

TimeAndDistanceMeasure::TimeAndDistanceMeasure(const char* DescriptionIn, float InitialVelocityIn,
                                               float TargetVelocityIn, float TargetDistanceIn)
    : Description(DescriptionIn), InitialVelocityMPH(InitialVelocityIn), FinalTargetVelocityMPH(TargetVelocityIn),
      FinalTargetDistanceMiles(TargetDistanceIn)
{
    Reset();
}

void TimeAndDistanceMeasure::Reset()
{
    PreStartConditionsMet = false;
    StartConditionsMet = false;
    MeasurementComplete = false;
    VelocityResultMPH = 0.f;
    DistanceResultMiles = 0.f;
    TimeResultSeconds = 0.f;
    ElapsedTime = 0.f;
}

void TimeAndDistanceMeasure::Update(float DeltaTime, const SimVec3& CurrentLocation, float CurrentVelocity)
{
    if (MeasurementComplete) {
        return;
    }

    const float CurrentVelocityMPH = CmSToMPH(CurrentVelocity);
    const float Tolerance = 0.1f;
    const bool Accelerating = FinalTargetDistanceMiles != 0.f || FinalTargetVelocityMPH > InitialVelocityMPH;

    if (!PreStartConditionsMet) {
        if (Accelerating) {
            if (CurrentVelocityMPH < (InitialVelocityMPH + Tolerance)) {
                PreStartConditionsMet = true;
            }
        } else {
            if (CurrentVelocityMPH >= InitialVelocityMPH) {
                PreStartConditionsMet = true;
            }
        }
        return;
    }

    if (!StartConditionsMet) {
        const bool Started = Accelerating ? CurrentVelocityMPH >= (InitialVelocityMPH + Tolerance)
                                          : CurrentVelocityMPH < InitialVelocityMPH;
        if (Started) {
            StartConditionsMet = true;
            ElapsedTime = 0.f;
            InitialLocation = CurrentLocation;
        }
        return;
    }

    ElapsedTime += DeltaTime;

    if (FinalTargetDistanceMiles != 0.f) {
        const float DistanceTravelledMiles = CmToMiles(size(CurrentLocation - InitialLocation));
        if (DistanceTravelledMiles > FinalTargetDistanceMiles) {
            MeasurementComplete = true;
        }
    } else if (FinalTargetVelocityMPH > InitialVelocityMPH) {
        if (CurrentVelocityMPH >= FinalTargetVelocityMPH) {
            MeasurementComplete = true;
        }
    } else {
        if (CurrentVelocityMPH <= FinalTargetVelocityMPH) {
            MeasurementComplete = true;
        }
    }

    if (MeasurementComplete) {
        VelocityResultMPH = CurrentVelocityMPH;
        DistanceResultMiles = CmToMiles(size(CurrentLocation - InitialLocation));
        TimeResultSeconds = ElapsedTime;
    }
}

void TimeAndDistanceMeasure::ToString(char* Out, uint32_t Capacity) const
{
    std::snprintf(Out, Capacity, "%s   Time: %1.2f Sec,   Dist: %1.3f Miles,   Speed: %3.1f MPH", Description,
                  static_cast<double>(TimeResultSeconds), static_cast<double>(DistanceResultMiles),
                  static_cast<double>(VelocityResultMPH));
}

PerformanceMeasure::PerformanceMeasure()
{
    Measures.Add(TimeAndDistanceMeasure("0 to 30 MPH", 0.f, 30.f, 0.f));
    Measures.Add(TimeAndDistanceMeasure("0 to 60 MPH", 0.f, 60.f, 0.f));
    Measures.Add(TimeAndDistanceMeasure("Quarter Mile Drag", 0.f, 0.f, 0.25f));
    Measures.Add(TimeAndDistanceMeasure("30 to 0 MPH", 30.f, 0.f, 0.f));
    Measures.Add(TimeAndDistanceMeasure("60 to 0 MPH", 60.f, 0.f, 0.f));
}

} // namespace vehicle
} // namespace ages
