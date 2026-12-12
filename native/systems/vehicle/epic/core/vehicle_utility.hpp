// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/VehicleUtility.h
//           Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Public/VehicleSystemTemplate.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Unit helpers, graphs, slip angle and performance measures. VehicleSystem<T>
// is the source's TVehicleSystem (VehicleSystemTemplate.h): a part holds a
// pointer to its setup. Floats and the sim frame (X forward, Y right, Z up,
// centimetres) throughout.
#ifndef AGES_VEHICLE_CORE_VEHICLE_UTILITY_HPP
#define AGES_VEHICLE_CORE_VEHICLE_UTILITY_HPP

#include "src/vmath.hpp"

namespace ages {
namespace vehicle {

// The setup pointer of a simulated part. The setup outlives the part and is not
// owned by it; a default-constructed part has none until it is assigned.
template <typename T>
class VehicleSystem {
public:
    VehicleSystem() = default;
    explicit VehicleSystem(const T* SetupIn) : SetupPtr(SetupIn) {}

    T& AccessSetup() { return const_cast<T&>(*SetupPtr); }
    const T& Setup() const { return *SetupPtr; }

    const T* SetupPtr = nullptr;
};

struct RealWorldConsts {
    static float WaterDensity() { return 997.0f; }    // kg / m3
    static float AirDensity() { return 1.225f; }      // kg / m3
    static float HalfAirDensity() { return 0.6125f; } // kg / m3
    static float DryRoadFriction() { return 0.7f; }   // friction coefficient
    static float WetRoadFriction() { return 0.4f; }   // friction coefficient
};

/* ---- units ---------------------------------------------------------------- */
inline float MToCmScaling() { return 100.f; }
inline float CmToMScaling() { return 0.01f; }
// revolutions per minute to radians per second
inline float RPMToOmega(float RPM) { return RPM * kPi / 30.f; }
// radians per second to revolutions per minute
inline float OmegaToRPM(float Omega) { return Omega * 30.f / kPi; }
inline float KmHToCmS(float KmH) { return KmH * 100000.f / 3600.f; }
inline float CmSToKmH(float CmS) { return CmS * 3600.f / 100000.f; }
inline float CmSToMPH(float CmS) { return CmS * 2236.94185f / 100000.f; }
inline float MPHToCmS(float MPH) { return MPH * 100000.f / 2236.94185f; }
inline float MPHToMS(float MPH) { return MPH * 1609.34f / 3600.f; }
inline float MSToMPH(float MS) { return MS * 3600.f / 1609.34f; }
inline float CmToM(float Cm) { return Cm * 0.01f; }
inline SimVec3 CmToM(const SimVec3& Cm) { return Cm * 0.01f; }
inline float MToCm(float M) { return M * 100.0f; }
inline SimVec3 MToCm(const SimVec3& M) { return M * 100.0f; }
inline float CmToMiles(float Cm) { return Cm * 0.0000062137119224f; }
inline float KmToMile(float Km) { return Km * 0.62137f; }
inline float MileToKm(float Miles) { return Miles * 1.60934f; }
inline float M2ToCm2(float M2) { return M2 * 100.f * 100.f; }
inline float Cm2ToM2(float Cm2) { return Cm2 / (100.f * 100.f); }
inline float DegToRad(float InDeg) { return InDeg * kPi / 180.f; }
inline float RadToDeg(float InRad) { return InRad * 180.f / kPi; }
inline float Sqr(float Val) { return Val * Val; }
// N*m to the sim's kg*cm^2/s^2
inline float TorqueMToCm(float TorqueIn) { return TorqueIn * 10000.0f; }
inline float TorqueCmToM(float TorqueIn) { return TorqueIn / 10000.0f; }

/* ---- 2D vector (graphs and steering geometry) ----------------------------- */
struct Vec2 {
    float X = 0.f;
    float Y = 0.f;

    Vec2() = default;
    Vec2(float InX, float InY) : X(InX), Y(InY) {}
    void Set(float InX, float InY) { X = InX; Y = InY; }
    float Size() const { return sqrt(X * X + Y * Y); }
    // Counter-clockwise rotation in degrees.
    Vec2 GetRotated(float AngleDeg) const
    {
        const float S = sin(DegToRad(AngleDeg));
        const float C = cos(DegToRad(AngleDeg));
        return Vec2(C * X - S * Y, S * X + C * Y);
    }
};
inline Vec2 operator+(const Vec2& A, const Vec2& B) { return Vec2(A.X + B.X, A.Y + B.Y); }
inline Vec2 operator-(const Vec2& A, const Vec2& B) { return Vec2(A.X - B.X, A.Y - B.Y); }

/* ---- graphs --------------------------------------------------------------- */
// Evenly spaced samples of a curve whose x runs 0..MaxX and y 0..MaxY.
class NormalisedGraph {
public:
    void Empty() { Graph.Empty(); }
    void AddNormalized(float Value) { Graph.Add(Value); }
    int32_t Num() const { return Graph.Num(); }
    int32_t Dropped() const { return Graph.Dropped(); }
    float GetValue(float InX, float MaxX = 1.0f, float MaxY = 1.0f) const;

private:
    FixedArray<float, AGES_VEHICLE_MAX_CURVE_POINTS> Graph;
};

// Points (x, y) added in order of x and assumed evenly spaced.
class Graph {
public:
    Graph() { Empty(); }

    void Empty();
    void Add(const Vec2& Value);
    float EvaluateY(float InX) const;
    bool IsEmpty() const { return Points.IsEmpty(); }
    int32_t Num() const { return Points.Num(); }
    int32_t Dropped() const { return Points.Dropped(); }

private:
    FixedArray<Vec2, AGES_VEHICLE_MAX_CURVE_POINTS> Points;
    Vec2 BoundsX; // X = min, Y = max
    Vec2 BoundsY;
};

/* ---- helpers --------------------------------------------------------------- */
class VehicleUtility {
public:
    // clamp value between 0 and 1
    static void ClampNormalRange(float& InOutValue) { InOutValue = clamp(InOutValue, 0.f, 1.f); }

    // Yaw angle in radians from a normalized forward facing vector
    static float YawFromForwardVectorRadians(const SimVec3& NormalizedForwardsVector)
    {
        return atan2(NormalizedForwardsVector.y, NormalizedForwardsVector.x);
    }
    static float PitchFromForwardVectorRadians(const SimVec3& V)
    {
        return atan2(V.z, sqrt(V.x * V.x + V.y * V.y));
    }
    static float RollFromRightVectorRadians(const SimVec3& V)
    {
        return atan2(V.z, sqrt(V.x * V.x + V.y * V.y));
    }

    // Turn radius from three points; 0 if they lie on a line. Inaccurate for
    // large radii.
    static float TurnRadiusFromThreePoints(const SimVec3& PtA, const SimVec3& PtB, const SimVec3& PtC);

    static float CalculateSlipAngle(float Y, float X)
    {
        float Value = 0.0f;
        const float LateralSpeedThreshold = 0.05f;
        if (abs(Y) > LateralSpeedThreshold) {
            Value = abs(atan2(Y, X));
            if (Value > kHalfPi) {
                Value = kPi - Value;
            }
        }
        return Value;
    }
};

/* ---- performance measures ------------------------------------------------- */
// AGES: time is the sum of the DeltaTime passed to Update (the source reads the
// wall clock), so results are deterministic.
class TimeAndDistanceMeasure {
public:
    TimeAndDistanceMeasure() = default;
    TimeAndDistanceMeasure(const char* DescriptionIn, float InitialVelocityIn, float TargetVelocityIn,
                           float TargetDistanceIn);

    void Reset();
    bool IsComplete() const { return MeasurementComplete; }
    // CurrentLocation in cm, CurrentVelocity in cm/s.
    void Update(float DeltaTime, const SimVec3& CurrentLocation, float CurrentVelocity);
    // Writes "name   Time: s Sec,   Dist: miles Miles,   Speed: v MPH".
    void ToString(char* Out, uint32_t Capacity) const;

    const char* GetDescription() const { return Description; }
    float GetTimeResultSeconds() const { return TimeResultSeconds; }
    float GetDistanceResultMiles() const { return DistanceResultMiles; }
    float GetVelocityResultMPH() const { return VelocityResultMPH; }

private:
    const char* Description = "";
    bool PreStartConditionsMet = false;
    bool StartConditionsMet = false;
    bool MeasurementComplete = false;

    SimVec3 InitialLocation = {0.f, 0.f, 0.f};
    float ElapsedTime = 0.f;

    float InitialVelocityMPH = 0.f;
    float FinalTargetVelocityMPH = 0.f;
    float FinalTargetDistanceMiles = 0.f;

    float VelocityResultMPH = 0.f;
    float DistanceResultMiles = 0.f;
    float TimeResultSeconds = 0.f;
};

class PerformanceMeasure {
public:
    enum class EMeasure : uint8_t {
        ZeroToThirtyMPH = 0,
        ZeroToSixtyMPH,
        QuarterMile,
        ThirtyToZeroMPH,
        SixtyToZeroMPH,
    };

    PerformanceMeasure();

    void AddMeasure(TimeAndDistanceMeasure& MeasureIn) { Measures.Add(MeasureIn); }
    const TimeAndDistanceMeasure& GetMeasure(int32_t MeasurementIdx) const { return Measures[MeasurementIdx]; }
    void ResetAll()
    {
        for (int32_t I = 0; I < Measures.Num(); I++) Measures[I].Reset();
    }
    void Update(float DeltaTime, const SimVec3& CurrentLocation, float CurrentVelocity)
    {
        for (int32_t I = 0; I < Measures.Num(); I++) Measures[I].Update(DeltaTime, CurrentLocation, CurrentVelocity);
    }
    int32_t GetNumMeasures() const { return Measures.Num(); }
    void Enable() { IsEnabledThisFrame = true; }
    bool IsEnabled() const { return IsEnabledThisFrame; }

private:
    bool IsEnabledThisFrame = false;
    FixedArray<TimeAndDistanceMeasure, 8> Measures;
};

} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_VEHICLE_UTILITY_HPP
