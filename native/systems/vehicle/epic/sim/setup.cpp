// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosWheeledVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosWheeledVehicleMovementComponent.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleWheel.h, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleWheel.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosVehicleMovementComponent.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/sim/setup.hpp"

#include <new>
#include <string.h>

namespace ages {
namespace vehicle {
namespace {

/* ---- validation ------------------------------------------------------------ */

bool Finite(const float* v, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
    {
        if (!__builtin_isfinite(v[i])) return false;
    }
    return true;
}
bool Finite(float v) { return __builtin_isfinite(v) != 0; }
bool Finite(const SimVec3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }
bool NonNegative(float v) { return Finite(v) && v >= 0.0f; }

bool ValidCurve(const ages_vehicle_curve& c)
{
    if (c.count > AGES_VEHICLE_MAX_CURVE_POINTS || (c.count > 0 && !c.points)) return false;
    for (uint32_t i = 0; i < c.count; ++i)
    {
        if (!Finite(c.points[i].x) || !Finite(c.points[i].y)) return false;
        if (i > 0 && c.points[i].x < c.points[i - 1].x) return false;
    }
    return true;
}

// A unit axis, or (0,0,0) for the default direction.
bool ValidAxis(const SimVec3& a)
{
    if (!Finite(a)) return false;
    const float len_sq = a.x * a.x + a.y * a.y + a.z * a.z;
    return len_sq == 0.0f || (len_sq > 0.99f && len_sq < 1.01f);
}

bool ValidWheel(const ages_vehicle_wheel_desc& w)
{
    return Finite(w.position) && Finite(w.radius) && w.radius > 0.0f && NonNegative(w.width)
        && ValidAxis(w.suspension_axis) && Finite(w.suspension_force_offset)
        && Finite(w.mass) && w.mass > 0.0f
        && NonNegative(w.suspension_max_raise) && NonNegative(w.suspension_max_drop)
        && NonNegative(w.spring_rate) && Finite(w.spring_preload) && NonNegative(w.damping_ratio)
        && NonNegative(w.wheel_load_ratio) && NonNegative(w.rollbar_scaling)
        && NonNegative(w.cornering_stiffness) && NonNegative(w.friction_multiplier)
        && NonNegative(w.side_slip_modifier) && NonNegative(w.slip_threshold)
        && NonNegative(w.skid_threshold) && Finite(w.max_steer_angle)
        && __builtin_fabsf(w.max_steer_angle) <= 180.0f && NonNegative(w.max_brake_torque)
        && NonNegative(w.max_handbrake_torque) && NonNegative(w.max_wheelspin_rotation)
        && w.axle >= AGES_VEHICLE_AXLE_UNDEFINED && w.axle <= AGES_VEHICLE_AXLE_REAR
        && w.sweep_shape >= AGES_VEHICLE_SWEEP_RAY && w.sweep_shape <= AGES_VEHICLE_SWEEP_SPHERE
        && w.external_torque_combine >= AGES_VEHICLE_TORQUE_COMBINE_NONE
        && w.external_torque_combine <= AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE
        && ValidCurve(w.lateral_slip_graph);
}

bool ValidEngine(const ages_vehicle_engine_desc& e)
{
    if (!ValidCurve(e.torque_curve)) return false;
    if (!NonNegative(e.max_torque) || !NonNegative(e.max_rpm) || !NonNegative(e.idle_rpm)
        || !NonNegative(e.brake_effect) || !NonNegative(e.rev_up_moi) || !NonNegative(e.rev_down_rate))
    {
        return false;
    }
    if (e.torque_curve.count == 0) return true; // no engine
    float Peak = 0.0f;
    for (uint32_t i = 0; i < e.torque_curve.count; ++i)
    {
        Peak = e.torque_curve.points[i].y > Peak ? e.torque_curve.points[i].y : Peak;
    }
    return Peak > 0.0f && e.max_rpm >= 1.0f && e.max_rpm <= 65535.0f && e.idle_rpm <= e.max_rpm
        && e.rev_up_moi > 0.0f;
}

bool ValidTransmission(const ages_vehicle_transmission_desc& t)
{
    if (t.type != AGES_VEHICLE_TRANSMISSION_MANUAL && t.type != AGES_VEHICLE_TRANSMISSION_AUTOMATIC) return false;
    if (t.forward_gear_count < 1 || t.forward_gear_count > AGES_VEHICLE_MAX_FORWARD_GEARS) return false;
    if (t.reverse_gear_count > AGES_VEHICLE_MAX_REVERSE_GEARS) return false;
    for (uint32_t i = 0; i < t.forward_gear_count; ++i)
    {
        if (!Finite(t.forward_ratios[i]) || t.forward_ratios[i] <= 0.0f) return false;
    }
    for (uint32_t i = 0; i < t.reverse_gear_count; ++i)
    {
        if (!Finite(t.reverse_ratios[i]) || t.reverse_ratios[i] <= 0.0f) return false;
    }
    return Finite(t.final_drive_ratio) && t.final_drive_ratio > 0.0f && NonNegative(t.change_up_rpm)
        && t.change_up_rpm <= 1.0e6f && NonNegative(t.change_down_rpm) && t.change_down_rpm <= 1.0e6f
        && NonNegative(t.gear_change_time) && NonNegative(t.efficiency);
}

bool ValidRate(const ages_vehicle_input_rate& r)
{
    return NonNegative(r.rise_rate) && NonNegative(r.fall_rate) && r.function >= AGES_VEHICLE_RESPONSE_LINEAR
        && r.function <= AGES_VEHICLE_RESPONSE_CUSTOM && ValidCurve(r.custom);
}

/* ---- resampling ------------------------------------------------------------ */

// A rich curve with linear segments, clamped at both ends.
float EvalCurve(const ages_vehicle_curve_point* Points, uint32_t Count, float X)
{
    if (X <= Points[0].x) return Points[0].y;
    for (uint32_t i = 1; i < Count; ++i)
    {
        if (X <= Points[i].x)
        {
            const float Span = Points[i].x - Points[i - 1].x;
            const float T = Span > 0.0f ? (X - Points[i - 1].x) / Span : 1.0f;
            return Points[i - 1].y + (Points[i].y - Points[i - 1].y) * T;
        }
    }
    return Points[Count - 1].y;
}

float PeakY(const ages_vehicle_curve_point* Points, uint32_t Count)
{
    float Peak = Points[0].y;
    for (uint32_t i = 1; i < Count; ++i) Peak = Points[i].y > Peak ? Points[i].y : Peak;
    return Peak;
}

constexpr float kNumSamples = 20.0f;

/* ---- Fill*Setup ------------------------------------------------------------ */

void FillWheelSetup(const ages_vehicle_wheel_desc& In, WheelConfig& Out)
{
    Out = WheelConfig();
    Out.Offset = In.position;
    Out.WheelMass = In.mass;
    Out.WheelRadius = In.radius;
    Out.WheelWidth = In.width;
    Out.MaxSteeringAngle = static_cast<int32_t>(In.max_steer_angle); // AGES: kept as in 5.9: truncates
    Out.MaxBrakeTorque = In.max_brake_torque;
    Out.HandbrakeTorque = In.max_handbrake_torque;
    Out.SteeringEnabled = (In.flags & AGES_VEHICLE_WHEEL_STEERING) != 0;
    Out.BrakeEnabled = (In.flags & AGES_VEHICLE_WHEEL_BRAKE) != 0;
    Out.HandbrakeEnabled = (In.flags & AGES_VEHICLE_WHEEL_HANDBRAKE) != 0;
    Out.EngineEnabled = (In.flags & AGES_VEHICLE_WHEEL_ENGINE) != 0; // may be overridden by the differential
    Out.TorqueRatio = 0.f; // calculated later after all wheel info is known
    Out.ABSEnabled = (In.flags & AGES_VEHICLE_WHEEL_ABS) != 0;
    Out.TractionControlEnabled = (In.flags & AGES_VEHICLE_WHEEL_TRACTION_CONTROL) != 0;
    Out.MaxSpinRotation = In.max_wheelspin_rotation;
    Out.AxleType = static_cast<WheelConfig::EAxleType>(In.axle);
    Out.FrictionMultiplier = In.friction_multiplier;
    Out.CorneringStiffness = In.cornering_stiffness * 100.0f; // AGES: ABI units (N/rad)
    Out.SideSlipModifier = In.side_slip_modifier;
    Out.SlipThreshold = In.slip_threshold * 100.0f;           // AGES: ABI units (m/s)
    Out.SkidThreshold = In.skid_threshold * 100.0f;           // AGES: ABI units (m/s)
    Out.ExternalTorqueCombineMethod =
        static_cast<WheelConfig::EExternalTorqueCombineMethod>(In.external_torque_combine);

    Out.LateralSlipGraph.Empty();
    const ages_vehicle_curve& Slip = In.lateral_slip_graph;
    const float MaxTime = Slip.count > 0 ? Slip.points[Slip.count - 1].x : 0.0f;
    if (MaxTime > 0.0f)
    {
        // AGES: kept as in 5.9: a float loop, so 20 or 21 samples.
        for (float X = 0; X <= MaxTime; X += (MaxTime / kNumSamples))
        {
            const float Y = EvalCurve(Slip.points, Slip.count, X) * 100.0f; // AGES: ABI units (N)
            Out.LateralSlipGraph.Add(Vec2(X, Y));
        }
    }
}

void FillSuspensionSetup(const ages_vehicle_wheel_desc& In, SuspensionConfig& Out)
{
    Out = SuspensionConfig();
    const SimVec3& Axis = In.suspension_axis;
    const bool bDefaultAxis = Axis.x == 0.0f && Axis.y == 0.0f && Axis.z == 0.0f;
    Out.SuspensionAxis = bDefaultAxis ? vec3(0.f, 0.f, -1.f) : Axis;
    Out.SuspensionForceOffset = In.suspension_force_offset;
    Out.SuspensionMaxRaise = In.suspension_max_raise;
    Out.SuspensionMaxDrop = In.suspension_max_drop;
    Out.MaxLength = In.suspension_max_drop + In.suspension_max_raise; // SetupSuspension
    Out.SpringRate = In.spring_rate;                  // AGES: ABI units: N/m is kg/s^2
    Out.SpringPreload = In.spring_preload * 100.0f;   // AGES: ABI units (N)
    Out.DampingRatio = In.damping_ratio;
    Out.WheelLoadRatio = In.wheel_load_ratio;
    Out.SuspensionSmoothing = clamp(static_cast<int32_t>(
        In.suspension_smoothing > 10u ? 10u : In.suspension_smoothing), 0, kNumSusAveraging);
}

void FillEngineSetup(const ages_vehicle_engine_desc& In, EngineConfig& Out)
{
    Out = EngineConfig();
    Out.TorqueCurve.Empty();
    const ages_vehicle_curve& Curve = In.torque_curve;
    const float Peak = PeakY(Curve.points, Curve.count);
    for (float X = 0; X <= In.max_rpm; X += (In.max_rpm / kNumSamples))
    {
        Out.TorqueCurve.AddNormalized(EvalCurve(Curve.points, Curve.count, X) / Peak);
    }
    Out.MaxTorque = In.max_torque;
    Out.MaxRPM = static_cast<uint16_t>(In.max_rpm);
    Out.EngineIdleRPM = static_cast<uint16_t>(In.idle_rpm);
    Out.EngineBrakeEffect = In.brake_effect;
    Out.EngineRevUpMOI = In.rev_up_moi;
    Out.EngineRevDownRate = In.rev_down_rate;
}

void FillTransmissionSetup(const ages_vehicle_transmission_desc& In, TransmissionConfig& Out)
{
    Out = TransmissionConfig();
    Out.TransmissionType = In.type == AGES_VEHICLE_TRANSMISSION_AUTOMATIC ? ETransmissionType::Automatic
                                                                          : ETransmissionType::Manual;
    Out.AutoReverse = (In.flags & AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE) != 0;
    Out.ChangeUpRPM = static_cast<uint32_t>(In.change_up_rpm);
    Out.ChangeDownRPM = static_cast<uint32_t>(In.change_down_rpm);
    Out.GearChangeTime = In.gear_change_time;
    Out.FinalDriveRatio = In.final_drive_ratio;
    Out.TransmissionEfficiency = In.efficiency;
    Out.ForwardRatios.Empty();
    for (uint32_t i = 0; i < In.forward_gear_count; ++i) Out.ForwardRatios.Add(In.forward_ratios[i]);
    Out.ReverseRatios.Empty();
    for (uint32_t i = 0; i < In.reverse_gear_count; ++i) Out.ReverseRatios.Add(In.reverse_ratios[i]);
}

// The source's default steering curve, x in MPH.
const ages_vehicle_curve_point kDefaultSteeringCurve[] = {{0.f, 1.f}, {20.f, 0.8f}, {60.f, 0.4f}, {120.f, 0.3f}};

// `Points` has x in MPH. No points: a scale of 1 at every speed.
void FillSteeringSetup(int32_t Type, float AngleRatio, const ages_vehicle_curve_point* Points, uint32_t Count,
                       float TrackWidth, float WheelBase, SteeringConfig& Out)
{
    Out = SteeringConfig();
    Out.SteeringType = static_cast<ESteerType>(Type);
    Out.AngleRatio = AngleRatio;
    Out.SpeedVsSteeringCurve.Empty();
    const float MaxX = Count > 0 ? Points[Count - 1].x : 0.0f;
    if (MaxX > 0.0f)
    {
        const float MaxValue = PeakY(Points, Count);
        for (float X = 0; X <= MaxX; X += (MaxX / kNumSamples))
        {
            // AGES: kept as in 5.9: the curve is normalised by its own peak.
            const float Y = MaxValue > 0.0f ? EvalCurve(Points, Count, X) / MaxValue : 0.0f;
            Out.SpeedVsSteeringCurve.Add(Vec2(X, Y));
        }
    }
    else
    {
        const float Y = Count > 0 ? (Points[0].y > 0.0f ? 1.0f : 0.0f) : 1.0f;
        Out.SpeedVsSteeringCurve.Add(Vec2(0.f, Y));
        Out.SpeedVsSteeringCurve.Add(Vec2(1.f, Y));
    }
    Out.TrackWidth = TrackWidth;
    Out.WheelBase = WheelBase;
}

void FillAerofoilSetup(const ages_vehicle_aerofoil_desc& In, AerofoilConfig& Out)
{
    Out = AerofoilConfig();
    const SimVec3& Up = In.up_axis;
    const bool bDefaultAxis = Up.x == 0.0f && Up.y == 0.0f && Up.z == 0.0f;
    Out.Type = static_cast<EAerofoilType>(In.type);
    // AGES: deviation from 5.9: the offset is already in cm and is used as such;
    // the source multiplies it by MToCmScaling again in ApplyAerofoilForces.
    Out.Offset = In.offset;
    Out.UpAxis = bDefaultAxis ? vec3(0.f, 0.f, -1.f) : Up;
    Out.Area = In.area;
    Out.Camber = In.camber;
    Out.MaxControlAngle = In.max_control_angle;
    Out.StallAngle = In.stall_angle;
    Out.LiftMultiplier = In.lift_multiplier;
    Out.DragMultiplier = In.drag_multiplier;
}

void FillThrusterSetup(const ages_vehicle_thruster_desc& In, ThrustConfig& Out)
{
    Out = ThrustConfig();
    const SimVec3& Axis = In.axis;
    const bool bDefaultAxis = Axis.x == 0.0f && Axis.y == 0.0f && Axis.z == 0.0f;
    Out.Type = static_cast<EThrustType>(In.type);
    Out.Offset = In.offset;
    Out.Axis = bDefaultAxis ? vec3(1.f, 0.f, 0.f) : Axis;
    Out.MaxThrustForce = MToCm(In.max_thrust_force); // AGES: ABI units (N)
    Out.MaxControlAngle = In.max_control_angle;
}

void FillInputRate(const ages_vehicle_input_rate& In, InputRate& Out)
{
    Out = InputRate();
    Out.RiseRate = In.rise_rate;
    Out.FallRate = In.fall_rate;
    Out.InputCurveFunction = In.function;
    Out.UserCurveCount = In.custom.count;
    for (uint32_t i = 0; i < In.custom.count; ++i) Out.UserCurve[i] = In.custom.points[i];
}

void FillInputSetup(const ages_vehicle_input_desc& In, InputConfig& Out)
{
    const ages_vehicle_input_rate* Rates[INPUT_COUNT] = {&In.steering, &In.throttle, &In.brake,
                                                         &In.handbrake, &In.pitch, &In.roll, &In.yaw};
    for (int32_t i = 0; i < INPUT_COUNT; ++i) FillInputRate(*Rates[i], Out.Rate[i]);
    Out.IdleBrakeInput = In.idle_brake_input;
    Out.StopThreshold = In.stop_threshold * 100.0f;                      // AGES: ABI units (m/s)
    Out.WrongDirectionThreshold = In.wrong_direction_threshold * 100.0f; // AGES: ABI units (m/s)
    Out.bReverseAsBrake = (In.flags & AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE) != 0;
    Out.bThrottleAsBrake = (In.flags & AGES_VEHICLE_DRIVE_THROTTLE_AS_BRAKE) != 0;
    Out.bParkEnabled = (In.flags & AGES_VEHICLE_DRIVE_PARK_ENABLED) != 0;
}

// CalculateWheelLayoutDimensions: full wheelbase (x) and track width (y), cm.
Vec2 CalculateWheelLayoutDimensions(const VehicleSetup& setup)
{
    Vec2 MaxSize(0.f, 0.f);
    for (uint32_t WheelIdx = 0; WheelIdx < setup.wheel_count; ++WheelIdx)
    {
        const SimVec3& WheelOffset = setup.wheels[WheelIdx].Offset;
        if (abs(WheelOffset.y) > MaxSize.Y) MaxSize.Y = abs(WheelOffset.y);
        if (abs(WheelOffset.x) > MaxSize.X) MaxSize.X = abs(WheelOffset.x);
    }
    MaxSize.X *= 2.0f;
    MaxSize.Y *= 2.0f;
    return MaxSize;
}

} // namespace

/* ---- configure ------------------------------------------------------------- */

ages_result ValidateDesc(const ages_vehicle_desc& d)
{
    if (d.size < sizeof(ages_vehicle_desc) || d.version != AGES_VEHICLE_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    if (d.wheel_count > AGES_VEHICLE_MAX_WHEELS || d.aerofoil_count > AGES_VEHICLE_MAX_AEROFOILS
        || d.thruster_count > AGES_VEHICLE_MAX_THRUSTERS)
    {
        return AGES_ERR_INVALID_ARG;
    }
    if ((d.wheel_count && !d.wheels) || (d.aerofoil_count && !d.aerofoils) || (d.thruster_count && !d.thrusters))
    {
        return AGES_ERR_INVALID_ARG;
    }
    if (d.differential < AGES_VEHICLE_DIFF_UNDEFINED || d.differential > AGES_VEHICLE_DIFF_RWD)
    {
        return AGES_ERR_INVALID_ARG;
    }
    if (!NonNegative(d.front_rear_split) || d.front_rear_split > 1.0f || !NonNegative(d.drag_coefficient)
        || !Finite(d.downforce_coefficient) || !NonNegative(d.drag_area) || !NonNegative(d.sleep_threshold)
        || !Finite(d.sleep_slope_limit))
    {
        return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < d.wheel_count; ++i)
    {
        if (!ValidWheel(d.wheels[i])) return AGES_ERR_INVALID_ARG;
    }
    if (d.engine && !ValidEngine(*d.engine)) return AGES_ERR_INVALID_ARG;
    if (d.transmission && !ValidTransmission(*d.transmission)) return AGES_ERR_INVALID_ARG;
    if (d.steering)
    {
        const ages_vehicle_steering_desc& s = *d.steering;
        if (s.type < AGES_VEHICLE_STEER_SINGLE_ANGLE || s.type > AGES_VEHICLE_STEER_ACKERMANN
            || !NonNegative(s.angle_ratio) || !ValidCurve(s.speed_curve))
        {
            return AGES_ERR_INVALID_ARG;
        }
    }
    for (uint32_t i = 0; i < d.aerofoil_count; ++i)
    {
        const ages_vehicle_aerofoil_desc& a = d.aerofoils[i];
        if (!Finite(a.offset) || !NonNegative(a.area) || !ValidAxis(a.up_axis) || !Finite(a.camber)
            || a.type < AGES_VEHICLE_AEROFOIL_FIXED || a.type > AGES_VEHICLE_AEROFOIL_ELEVATOR
            || !Finite(a.max_control_angle) || !Finite(a.stall_angle) || a.stall_angle <= 0.0f
            || !Finite(a.lift_multiplier) || !Finite(a.drag_multiplier))
        {
            return AGES_ERR_INVALID_ARG;
        }
    }
    for (uint32_t i = 0; i < d.thruster_count; ++i)
    {
        const ages_vehicle_thruster_desc& t = d.thrusters[i];
        if (!Finite(t.offset) || !Finite(t.max_thrust_force) || !ValidAxis(t.axis)
            || t.type < AGES_VEHICLE_THRUSTER_FIXED || t.type > AGES_VEHICLE_THRUSTER_HELICOPTER_ROTOR
            || !Finite(t.max_control_angle))
        {
            return AGES_ERR_INVALID_ARG;
        }
    }
    if (d.arcade)
    {
        // Every field after the flags is a float.
        float Values[sizeof(ages_vehicle_arcade_desc) / 4 - 1];
        memcpy(Values, &d.arcade->yaw_torque_scaling, sizeof(Values));
        if (!Finite(Values, sizeof(Values) / 4)) return AGES_ERR_INVALID_ARG;
    }
    if (d.input)
    {
        const ages_vehicle_input_desc& in = *d.input;
        if (!ValidRate(in.throttle) || !ValidRate(in.brake) || !ValidRate(in.steering) || !ValidRate(in.handbrake)
            || !ValidRate(in.pitch) || !ValidRate(in.roll) || !ValidRate(in.yaw)
            || !NonNegative(in.idle_brake_input) || !NonNegative(in.stop_threshold)
            || !NonNegative(in.wrong_direction_threshold))
        {
            return AGES_ERR_INVALID_ARG;
        }
    }
    return AGES_OK;
}

void FillVehicleSetup(const ages_vehicle_desc& d, VehicleSetup& setup)
{
    setup.wheel_count = d.wheel_count;
    setup.aerofoil_count = d.aerofoil_count;
    setup.thruster_count = d.thruster_count;

    for (uint32_t i = 0; i < d.wheel_count; ++i)
    {
        FillWheelSetup(d.wheels[i], setup.wheels[i]);
        FillSuspensionSetup(d.wheels[i], setup.suspension[i]);
        setup.rollbar_scaling[i] = d.wheels[i].rollbar_scaling;
    }

    setup.bSuspensionEnabled = (d.flags & AGES_VEHICLE_DISABLE_SUSPENSION) == 0;
    setup.bWheelFrictionEnabled = (d.flags & AGES_VEHICLE_DISABLE_WHEEL_FRICTION) == 0;
    setup.bMechanicalSimEnabled = (d.flags & AGES_VEHICLE_DISABLE_MECHANICAL) == 0
        && d.engine && d.engine->torque_curve.count > 0; // no torque curve: no mechanical sim
    setup.bLegacyWheelFrictionPosition = (d.flags & AGES_VEHICLE_LEGACY_FRICTION_POINT) != 0;

    if (setup.bMechanicalSimEnabled) FillEngineSetup(*d.engine, setup.engine);
    else setup.engine = EngineConfig();

    ages_vehicle_transmission_desc Transmission;
    ages_vehicle_input_desc Input;
    if (d.transmission) Transmission = *d.transmission;
    else sim_desc_defaults(AGES_VEHICLE_DEFAULTS_TRANSMISSION, &Transmission, sizeof(Transmission));
    if (d.input) Input = *d.input;
    else sim_desc_defaults(AGES_VEHICLE_DEFAULTS_INPUT, &Input, sizeof(Input));

    FillTransmissionSetup(Transmission, setup.transmission);
    setup.transmission_type = setup.transmission.TransmissionType;
    setup.differential.DifferentialType = static_cast<EDifferentialType>(d.differential);
    setup.differential.FrontRearSplit = d.front_rear_split;

    const Vec2 Dimensions = CalculateWheelLayoutDimensions(setup);
    if (d.steering)
    {
        const ages_vehicle_curve& Curve = d.steering->speed_curve;
        ages_vehicle_curve_point Mph[AGES_VEHICLE_MAX_CURVE_POINTS];
        for (uint32_t i = 0; i < Curve.count; ++i)
        {
            Mph[i] = {Curve.points[i].x * 2.23694f, Curve.points[i].y}; // AGES: ABI units (m/s)
        }
        FillSteeringSetup(d.steering->type, d.steering->angle_ratio, Mph, Curve.count, Dimensions.Y, Dimensions.X,
                          setup.steering);
    }
    else
    {
        FillSteeringSetup(AGES_VEHICLE_STEER_ANGLE_RATIO, 0.7f, kDefaultSteeringCurve, 4, Dimensions.Y,
                          Dimensions.X, setup.steering);
    }

    // FillAerodynamicsSetup: drag_area is ChassisWidth * ChassisHeight in m^2.
    setup.aerodynamics.DragCoefficient = d.drag_coefficient;
    setup.aerodynamics.DownforceCoefficient = d.downforce_coefficient;
    setup.aerodynamics.AreaMetresSquared = d.drag_area;

    for (uint32_t i = 0; i < d.aerofoil_count; ++i) FillAerofoilSetup(d.aerofoils[i], setup.aerofoils[i]);
    for (uint32_t i = 0; i < d.thruster_count; ++i) FillThrusterSetup(d.thrusters[i], setup.thrusters[i]);

    ages_vehicle_arcade_desc Arcade;
    if (d.arcade) Arcade = *d.arcade;
    else sim_desc_defaults(AGES_VEHICLE_DEFAULTS_ARCADE, &Arcade, sizeof(Arcade));

    TorqueControlConfig& Torque = setup.torque_control;
    Torque.Enabled = (Arcade.flags & AGES_VEHICLE_ARCADE_TORQUE_CONTROL) != 0;
    Torque.YawTorqueScaling = Arcade.yaw_torque_scaling;
    Torque.YawFromSteering = Arcade.yaw_from_steering;
    Torque.YawFromRollTorqueScaling = Arcade.yaw_from_roll_torque_scaling;
    Torque.PitchTorqueScaling = Arcade.pitch_torque_scaling;
    Torque.RollTorqueScaling = Arcade.roll_torque_scaling;
    Torque.RollFromSteering = Arcade.roll_from_steering;
    Torque.RotationDamping = Arcade.torque_rotation_damping;

    TargetRotationControlConfig& Target = setup.target_rotation;
    Target.Enabled = (Arcade.flags & AGES_VEHICLE_ARCADE_TARGET_ROTATION) != 0;
    Target.bRollVsSpeedEnabled = (Arcade.flags & AGES_VEHICLE_ARCADE_ROLL_VS_SPEED) != 0;
    Target.RollControlScaling = Arcade.roll_control_scaling;
    Target.RollMaxAngle = Arcade.roll_max_angle;
    Target.PitchControlScaling = Arcade.pitch_control_scaling;
    Target.PitchMaxAngle = Arcade.pitch_max_angle;
    Target.RotationStiffness = Arcade.rotation_stiffness;
    Target.RotationDamping = Arcade.target_rotation_damping;
    Target.MaxAccel = Arcade.max_accel;
    Target.AutoCentreRollStrength = Arcade.auto_centre_roll_strength;
    Target.AutoCentrePitchStrength = Arcade.auto_centre_pitch_strength;
    Target.AutoCentreYawStrength = Arcade.auto_centre_yaw_strength;

    setup.stabilize.Enabled = (Arcade.flags & AGES_VEHICLE_ARCADE_STABILIZE) != 0;
    setup.stabilize.AltitudeHoldZ = Arcade.altitude_hold;
    setup.stabilize.PositionHoldXY = Arcade.position_hold;

    FillInputSetup(Input, setup.input);
    setup.input.bAutoReverse = setup.transmission.AutoReverse;

    setup.SleepThreshold = d.sleep_threshold * 100.0f; // AGES: ABI units (m/s)
    setup.SleepSlopeLimit = d.sleep_slope_limit;
    setup.bSleepDisabled = (d.flags & AGES_VEHICLE_DISABLE_SLEEP) != 0;
}

/* ---- SetupVehicle ---------------------------------------------------------- */

void SetupVehicle(VehicleSetup& setup, WheeledVehicle& PVehicle)
{
    // Rebuild every part sim from the configs, so all dynamic state is fresh.
    PVehicle.~WheeledVehicle();
    ::new (static_cast<void*>(&PVehicle)) WheeledVehicle();

    PVehicle.bSuspensionEnabled = setup.bSuspensionEnabled;
    PVehicle.bMechanicalSimEnabled = setup.bMechanicalSimEnabled;
    PVehicle.bWheelFrictionEnabled = setup.bWheelFrictionEnabled;
    PVehicle.bLegacyWheelFrictionPosition = setup.bLegacyWheelFrictionPosition;
    const EDifferentialType DifferentialType = setup.differential.DifferentialType;

    PVehicle.Aerodynamics.Add(AerodynamicsSim(&setup.aerodynamics));

    for (uint32_t i = 0; i < setup.aerofoil_count; ++i) PVehicle.Aerofoils.Add(Aerofoil(&setup.aerofoils[i]));
    for (uint32_t i = 0; i < setup.thruster_count; ++i) PVehicle.Thrusters.Add(ThrustSim(&setup.thrusters[i]));

    uint32_t NumDrivenWheels = 0;
    for (uint32_t WheelIdx = 0; WheelIdx < setup.wheel_count; ++WheelIdx)
    {
        WheelConfig& Config = setup.wheels[WheelIdx];

        // AGES: the differential picks the driven axles only when it is defined,
        // as ages_vehicle.h says (the source also clears them when it is not).
        if (Config.AxleType != WheelConfig::UndefinedAxle && DifferentialType != EDifferentialType::UndefinedDrive)
        {
            const bool bFront = Config.AxleType == WheelConfig::Front;
            Config.EngineEnabled = DifferentialType == EDifferentialType::AllWheelDrive
                || (bFront ? DifferentialType == EDifferentialType::FrontWheelDrive
                           : DifferentialType == EDifferentialType::RearWheelDrive);
        }

        WheelSim Sim(&Config);
        Sim.SetWheelRadius(Config.WheelRadius);
        Sim.SetWheelIndex(WheelIdx);
        PVehicle.Wheels.Add(Sim);

        SuspensionSim Suspension(&setup.suspension[WheelIdx]);
        Suspension.SetSpringIndex(WheelIdx);
        Suspension.SetLocalRestingPosition(Config.Offset);
        PVehicle.Suspension.Add(Suspension);

        if (Config.EngineEnabled) NumDrivenWheels++;
    }
    PVehicle.NumDrivenWheels = NumDrivenWheels;

    // Axles. AGES: the source groups wheels that share a wheel class; here, wheels
    // with the same axle type at the same longitudinal position.
    bool bGrouped[AGES_VEHICLE_MAX_WHEELS] = {};
    for (uint32_t First = 0; First < setup.wheel_count; ++First)
    {
        if (bGrouped[First]) continue;
        AxleSim Axle;
        Axle.Setup.RollbarScaling = setup.rollbar_scaling[First];
        for (uint32_t Other = First; Other < setup.wheel_count; ++Other)
        {
            if (!bGrouped[Other] && setup.wheels[Other].AxleType == setup.wheels[First].AxleType
                && abs(setup.wheels[Other].Offset.x - setup.wheels[First].Offset.x) < 1.0f)
            {
                bGrouped[Other] = true;
                Axle.Setup.WheelIndex.Add(static_cast<uint16_t>(Other));
            }
        }
        PVehicle.Axles.Add(Axle);
    }

    if (PVehicle.bMechanicalSimEnabled)
    {
        PVehicle.Engine.Add(EngineSim(&setup.engine));
        setup.transmission.TransmissionType = setup.transmission_type;
        PVehicle.Transmission.Add(TransmissionSim(&setup.transmission));
        PVehicle.Differential.Add(DifferentialSim(&setup.differential));

        // Setup override of wheel TorqueRatio & EngineEnabled from vehicle differential settings
        for (uint32_t WheelIdx = 0; WheelIdx < setup.wheel_count; ++WheelIdx)
        {
            WheelSim& PWheel = PVehicle.Wheels[WheelIdx];
            const bool IsWheelPowered = TransmissionUtility::IsWheelPowered(DifferentialType,
                PWheel.Setup().AxleType, PWheel.EngineEnabled);
            PWheel.AccessSetup().EngineEnabled = IsWheelPowered;
            PWheel.EngineEnabled = IsWheelPowered;
        }
        for (uint32_t WheelIdx = 0; WheelIdx < setup.wheel_count; ++WheelIdx)
        {
            PVehicle.Wheels[WheelIdx].AccessSetup().TorqueRatio = TransmissionUtility::GetTorqueRatioForWheel(
                PVehicle.GetDifferential(), static_cast<int32_t>(WheelIdx), PVehicle.Wheels.begin(),
                PVehicle.Wheels.Num());
        }
    }

    PVehicle.Steering.Add(SteeringSim(&setup.steering));
    PVehicle.TorqueControlSims.Add(TorqueControlSim(&setup.torque_control));
    PVehicle.TargetRotationControlSims.Add(TargetRotationControlSim(&setup.target_rotation));
    PVehicle.StabilizeControlSims.Add(StabilizeControlSim(&setup.stabilize));
}

/* ---- defaults ------------------------------------------------------------- */

ages_result sim_desc_defaults(int32_t kind, void* out, uint32_t out_size)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    switch (kind)
    {
    case AGES_VEHICLE_DEFAULTS_VEHICLE:
    {
        if (out_size != sizeof(ages_vehicle_desc)) break;
        ages_vehicle_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_VEHICLE_DESC_VERSION;
        d.differential = AGES_VEHICLE_DIFF_RWD;
        d.front_rear_split = 0.5f;
        d.drag_coefficient = 0.3f;
        d.downforce_coefficient = 0.3f;
        d.drag_area = 2.52f; // 180 cm x 140 cm
        d.sleep_threshold = 0.1f;
        d.sleep_slope_limit = 0.866f; // cos(30)
        memcpy(out, &d, sizeof(d));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_WHEEL:
    {
        if (out_size != sizeof(ages_vehicle_wheel_desc)) break;
        ages_vehicle_wheel_desc w = {};
        w.radius = 0.32f; // geometry in metres; the host converts
        w.width = 0.20f;
        w.mass = 20.0f;
        w.suspension_max_raise = 0.10f;
        w.suspension_max_drop = 0.10f;
        w.spring_rate = 25000.0f;
        w.spring_preload = 50.0f;
        w.damping_ratio = 0.5f;
        w.wheel_load_ratio = 0.5f;
        w.rollbar_scaling = 0.15f;
        w.cornering_stiffness = 100000.0f;
        w.friction_multiplier = 2.0f;
        w.side_slip_modifier = 1.0f;
        w.slip_threshold = 0.2f;
        w.skid_threshold = 0.2f;
        w.max_steer_angle = 50.0f;
        w.max_brake_torque = 1500.0f;
        w.max_handbrake_torque = 3000.0f;
        w.max_wheelspin_rotation = 30.0f;
        w.flags = AGES_VEHICLE_WHEEL_BRAKE;
        memcpy(out, &w, sizeof(w));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_ENGINE:
    {
        if (out_size != sizeof(ages_vehicle_engine_desc)) break;
        ages_vehicle_engine_desc e = {};
        e.max_torque = 300.0f;
        e.max_rpm = 4500.0f;
        e.idle_rpm = 1200.0f;
        e.brake_effect = 0.05f;
        e.rev_up_moi = 5.0f;
        e.rev_down_rate = 600.0f;
        memcpy(out, &e, sizeof(e));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_TRANSMISSION:
    {
        if (out_size != sizeof(ages_vehicle_transmission_desc)) break;
        ages_vehicle_transmission_desc t = {};
        t.type = AGES_VEHICLE_TRANSMISSION_AUTOMATIC;
        t.flags = AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE;
        t.forward_gear_count = 4;
        t.reverse_gear_count = 1;
        t.forward_ratios[0] = 2.85f;
        t.forward_ratios[1] = 2.02f;
        t.forward_ratios[2] = 1.35f;
        t.forward_ratios[3] = 1.0f;
        t.reverse_ratios[0] = 2.86f;
        t.final_drive_ratio = 3.08f;
        t.change_up_rpm = 4000.0f;
        t.change_down_rpm = 2000.0f;
        t.gear_change_time = 0.4f;
        t.efficiency = 0.9f;
        memcpy(out, &t, sizeof(t));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_STEERING:
    {
        // The curve is not set (the library holds no pointer for the host).
        // A vehicle desc with a null steering pointer uses the source's curve.
        if (out_size != sizeof(ages_vehicle_steering_desc)) break;
        ages_vehicle_steering_desc s = {};
        s.type = AGES_VEHICLE_STEER_ANGLE_RATIO;
        s.angle_ratio = 0.7f;
        memcpy(out, &s, sizeof(s));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_AEROFOIL:
    {
        if (out_size != sizeof(ages_vehicle_aerofoil_desc)) break;
        ages_vehicle_aerofoil_desc a = {};
        a.area = 1.0f;
        a.camber = 3.0f;
        a.stall_angle = 16.0f;
        a.lift_multiplier = 1.0f;
        a.drag_multiplier = 1.0f; // up_axis (0,0,0): -up
        memcpy(out, &a, sizeof(a));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_THRUSTER:
    {
        if (out_size != sizeof(ages_vehicle_thruster_desc)) break;
        ages_vehicle_thruster_desc t = {}; // axis (0,0,0): forward
        memcpy(out, &t, sizeof(t));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_ARCADE:
    {
        if (out_size != sizeof(ages_vehicle_arcade_desc)) break;
        ages_vehicle_arcade_desc a = {};
        a.torque_rotation_damping = 0.02f;
        a.target_rotation_damping = 0.2f;
        a.altitude_hold = 4.0f;
        a.position_hold = 8.0f;
        memcpy(out, &a, sizeof(a));
        return AGES_OK;
    }
    case AGES_VEHICLE_DEFAULTS_INPUT:
    {
        if (out_size != sizeof(ages_vehicle_input_desc)) break;
        ages_vehicle_input_desc in = {};
        const auto Rate = [](float Rise, float Fall, int32_t Function) {
            ages_vehicle_input_rate r = {};
            r.rise_rate = Rise;
            r.fall_rate = Fall;
            r.function = Function;
            return r;
        };
        in.throttle = Rate(6.0f, 10.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.brake = Rate(6.0f, 10.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.steering = Rate(2.5f, 5.0f, AGES_VEHICLE_RESPONSE_SQUARED);
        in.handbrake = Rate(12.0f, 12.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.pitch = Rate(6.0f, 10.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.roll = Rate(6.0f, 10.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.yaw = Rate(6.0f, 10.0f, AGES_VEHICLE_RESPONSE_LINEAR);
        in.stop_threshold = 0.1f;
        in.wrong_direction_threshold = 1.0f;
        in.flags = AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE;
        memcpy(out, &in, sizeof(in));
        return AGES_OK;
    }
    default:
        break;
    }
    return AGES_ERR_INVALID_ARG;
}

} // namespace vehicle
} // namespace ages
