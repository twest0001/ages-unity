// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosWheeledVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/VehicleAnimationInstance.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/sim/wheeled_simulation.hpp"

#include "epic/core/suspension_utility.hpp"

namespace ages {
namespace vehicle {

// AGES: deviates from 5.9, which applies engine braking above 1e-8 cm/s. At
// rest that threshold is float noise, so the brake torque flickers.
static constexpr float kEngineBrakeMinSpeed = 0.1f; // cm/s

void WheeledSimulation::CaptureState(const SimBody& body, float gravity_z, float DeltaTime)
{
    state.world = body.pose;
    state.velocity = body.linear_velocity;
    state.angular_velocity = body.angular_velocity;
    state.com = body.center_of_mass;
    state.mass = body.mass;
    state.local_com = pose_inverse_transform_position(body.pose, body.center_of_mass);

    state.up = pose_transform_vector(state.world, vec3(0.f, 0.f, 1.f));
    state.forward = pose_transform_vector(state.world, vec3(1.f, 0.f, 0.f));
    state.right = pose_transform_vector(state.world, vec3(0.f, 1.f, 0.f));

    state.local_velocity = pose_inverse_transform_vector(state.world, state.velocity);
    // AGES: a TELEPORTED body has no velocity history.
    if (body.flags & AGES_VEHICLE_BODY_TELEPORTED) state.last_local_velocity = state.local_velocity;
    state.local_acceleration = (state.local_velocity - state.last_local_velocity) / DeltaTime;
    const float G = abs(gravity_z);
    state.local_g_force = G > kSmallNumber ? state.local_acceleration / G : zero_vector();
    state.last_local_velocity = state.local_velocity;

    state.forward_speed = dot(state.velocity, state.forward);
    state.forwards_acceleration = state.local_acceleration.x;
}

SimVec3 WheeledSimulation::VelocityAtPoint(const SimVec3& WorldPoint) const
{
    return state.velocity - cross(WorldPoint - state.com, state.angular_velocity);
}

void WheeledSimulation::CaptureWheelStates()
{
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Suspension.Num(); WheelIdx++) {
        WheelState& W = wheels[WheelIdx];
        W.world_location = pose_transform_position(state.world, vehicle.Suspension[WheelIdx].GetLocalRestingPosition());
        W.world_velocity = VelocityAtPoint(W.world_location);
        W.local_velocity = pose_inverse_transform_vector(state.world, W.world_velocity);
        vehicle.Suspension[WheelIdx].UpdateWorldRaycastLocation(state.world, vehicle.Wheels[WheelIdx].GetEffectiveRadius(),
                                                                W.trace);
    }
}

void WheeledSimulation::SetupSuspension(float gravity_z)
{
    const int32_t Num = vehicle.Suspension.Num();
    if (Num == 0) return;
    const float TotalMass = max(state.mass, 1.0f);

    SimVec3 LocalSpringPositions[AGES_VEHICLE_MAX_WHEELS] = {};
    for (int32_t SpringIdx = 0; SpringIdx < Num; SpringIdx++) {
        LocalSpringPositions[SpringIdx] = vehicle.Suspension[SpringIdx].GetLocalRestingPosition();
    }
    float OutSprungMasses[AGES_VEHICLE_MAX_WHEELS] = {};
    // AGES: the centre of mass is the host body's; the source assumes the
    // vehicle origin.
    if (!SuspensionUtility::ComputeSprungMasses(LocalSpringPositions, Num, state.local_com, TotalMass,
                                                OutSprungMasses)) {
        // if the sprung mass calc fails fall back to something that will still simulate
        for (int32_t Index = 0; Index < Num; Index++) {
            OutSprungMasses[Index] = TotalMass / static_cast<float>(Num);
        }
    }

    for (int32_t SpringIdx = 0; SpringIdx < Num; SpringIdx++) {
        SuspensionConfig& Setup = vehicle.Suspension[SpringIdx].AccessSetup();
        const float Mass = max(OutSprungMasses[SpringIdx], kKindaSmallNumber);
        const float Damping = SuspensionUtility::ComputeDamping(Setup.SpringRate, Mass, Setup.DampingRatio);
        Setup.ReboundDamping = Damping;
        Setup.CompressionDamping = Damping;
        // AGES: gravity is the host's vector (GravityZ in the source).
        Setup.RestingForce = OutSprungMasses[SpringIdx] * -gravity_z;
    }
}

SimQuery WheeledSimulation::Query(uint32_t WheelIdx) const
{
    const SuspensionTrace& Trace = wheels[WheelIdx].trace;
    SimQuery Q = {};
    Q.origin = Trace.Start;
    Q.direction = Trace.TraceDir();
    Q.distance = Trace.Length();
    if (sweep_shape[WheelIdx] == AGES_VEHICLE_SWEEP_SPHERE) {
        // AGES: kept as in 5.9: the sweep starts one radius back and ends at
        // the same place, and its distance is later used unchanged.
        const float WheelRadius = vehicle.Wheels[static_cast<int32_t>(WheelIdx)].Re;
        Q.radius = WheelRadius;
        Q.origin = Trace.Start - Q.direction * WheelRadius;
        Q.distance = size(Trace.End - Q.origin);
    }
    return Q;
}

void WheeledSimulation::TakeHits(const SimHit* hits)
{
    state.bVehicleInAir = true;
    int32_t NumWheelsOnGround = 0;
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        WheelState& W = wheels[WheelIdx];
        W.contact_force = zero_vector();
        W.hit = hits ? hits[WheelIdx] : SimHit{};
        W.bBlockingHit = vehicle.bSuspensionEnabled && (W.hit.flags & AGES_VEHICLE_HIT) != 0
            && is_finite(W.hit.distance) && is_finite(W.hit.position.x) && is_finite(W.hit.position.y)
            && is_finite(W.hit.position.z) && is_finite(W.hit.normal.x) && is_finite(W.hit.normal.y)
            && is_finite(W.hit.normal.z) && is_finite(W.hit.friction);

        // tell systems who care that wheel is touching the ground
        vehicle.Wheels[WheelIdx].SetOnGround(W.bBlockingHit);

        // only requires one wheel to be on the ground for the vehicle to be NOT in the air
        if (vehicle.Wheels[WheelIdx].InContact()) {
            state.bVehicleInAir = false;
            NumWheelsOnGround++;
        }
    }
    state.bAllWheelsOnGround = (NumWheelsOnGround == vehicle.Wheels.Num());
}

void WheeledSimulation::ApplyInput(const ControlInputs& Inputs)
{
    for (int32_t AerofoilIdx = 0; AerofoilIdx < vehicle.Aerofoils.Num(); AerofoilIdx++) {
        Aerofoil& Foil = vehicle.GetAerofoil(AerofoilIdx);
        switch (Foil.Setup().Type) {
        case EAerofoilType::Rudder:
            Foil.SetControlSurface(-Inputs.YawInput);
            break;
        case EAerofoilType::Elevator:
            Foil.SetControlSurface(Inputs.PitchInput);
            break;
        case EAerofoilType::Wing:
            Foil.SetControlSurface(Foil.Setup().Offset.y < 0.0f ? Inputs.RollInput : -Inputs.RollInput);
            break;
        default:
            break;
        }
    }

    for (int32_t ThrusterIdx = 0; ThrusterIdx < vehicle.Thrusters.Num(); ThrusterIdx++) {
        ThrustSim& Thruster = vehicle.GetThruster(ThrusterIdx);
        Thruster.SetThrottle(Inputs.ThrottleInput);
        switch (Thruster.Setup().Type) {
        case EThrustType::HelicopterRotor:
            Thruster.SetPitch(Inputs.PitchInput);
            Thruster.SetRoll(Inputs.RollInput);
            break;
        case EThrustType::Rudder:
            Thruster.SetYaw(-Inputs.YawInput - Inputs.SteeringInput);
            break;
        case EThrustType::Elevator:
            Thruster.SetPitch(Inputs.PitchInput);
            break;
        case EThrustType::Wing:
            Thruster.SetRoll(Thruster.Setup().Offset.y < 0.0f ? Inputs.RollInput : -Inputs.RollInput);
            break;
        default:
            break;
        }
    }

    bool bGearUp = Inputs.GearUpInput;
    bool bGearDown = Inputs.GearDownInput;
    float EngineBraking = 0.f;
    if (vehicle.HasTransmission() && vehicle.HasEngine()) {
        EngineSim& PEngine = vehicle.GetEngine();
        TransmissionSim& PTransmission = vehicle.GetTransmission();

        PTransmission.AccessSetup().TransmissionType = static_cast<ETransmissionType>(Inputs.TransmissionType);
        if (bGearUp) PTransmission.ChangeUp();
        if (bGearDown) PTransmission.ChangeDown();

        PEngine.SetThrottle(Inputs.ThrottleInput * Inputs.ThrottleInput);
        EngineBraking = PEngine.GetEngineRPM() * PEngine.Setup().EngineBrakeEffect;
    }

    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        WheelSim& PWheel = vehicle.Wheels[WheelIdx];

        // AGES: external torques persist until set again (the ABI), so they are
        // handed to the wheel every step; this must come before the brake
        // inputs, because the override call clears the engine braking flag.
        PWheel.SetDriveTorque(0.f);
        PWheel.SetDriveTorqueOverride(TorqueMToCm(external_drive_torque[WheelIdx]));
        PWheel.SetBrakeTorqueOverride(TorqueMToCm(external_brake_torque[WheelIdx]));

        float EngineBrakingForce = 0.0f;
        if ((Inputs.ThrottleInput < kSmallNumber) && abs(state.forward_speed) > kEngineBrakeMinSpeed && PWheel.EngineEnabled) {
            EngineBrakingForce = EngineBraking;
        }

        if (PWheel.BrakeEnabled) {
            const float BrakeForce = PWheel.MaxBrakeTorque * Inputs.BrakeInput;
            PWheel.SetBrakeTorque(TorqueMToCm(BrakeForce + EngineBrakingForce),
                                  abs(EngineBrakingForce) > abs(BrakeForce));
        } else {
            PWheel.SetBrakeTorque(TorqueMToCm(EngineBraking), true);
        }

        if ((Inputs.HandbrakeInput != 0.f && PWheel.HandbrakeEnabled) || Inputs.ParkingEnabled) {
            const float HandbrakeForce =
                Inputs.ParkingEnabled ? PWheel.HandbrakeTorque : (Inputs.HandbrakeInput * PWheel.HandbrakeTorque);
            PWheel.SetBrakeTorque(TorqueMToCm(HandbrakeForce));
        }
    }
}

void WheeledSimulation::UpdateSimulation(float DeltaTime, const ControlInputs& Inputs)
{
    ApplyAerodynamics();
    ApplyAerofoilForces(DeltaTime);
    ApplyThrustForces(DeltaTime);
    ApplyTorqueControl(DeltaTime, Inputs);

    if (vehicle.bMechanicalSimEnabled) ProcessMechanicalSimulation(DeltaTime);
    if (vehicle.bSuspensionEnabled) ApplySuspensionForces(DeltaTime);
    ProcessSteering(Inputs);
    if (vehicle.bWheelFrictionEnabled) ApplyWheelFrictionForces(DeltaTime);
}

void WheeledSimulation::ApplyAerodynamics()
{
    // This force applied all the time whether the vehicle is on the ground or not
    const SimVec3 LocalDragLiftForce =
        vehicle.GetAerodynamics().GetCombinedForces(CmToM(state.forward_speed)) * MToCmScaling();
    forces.AddForce(pose_transform_vector(state.world, LocalDragLiftForce));
}

void WheeledSimulation::ApplyAerofoilForces(float DeltaTime)
{
    const int32_t Num = vehicle.Aerofoils.Num();
    SimVec3 VelocityLocal[AGES_VEHICLE_MAX_AEROFOILS];
    const float Altitude = state.world.pos.z;

    // Work out velocity at each aerofoil before applying any forces so there's no bias on the first ones processed
    for (int32_t AerofoilIdx = 0; AerofoilIdx < Num; AerofoilIdx++) {
        // AGES: deviation from 5.9: the offset is in cm and is not scaled again.
        const SimVec3 WorldLocation =
            pose_transform_position(state.world, vehicle.GetAerofoil(AerofoilIdx).Setup().Offset);
        VelocityLocal[AerofoilIdx] = pose_inverse_transform_vector(state.world, VelocityAtPoint(WorldLocation));
    }

    for (int32_t AerofoilIdx = 0; AerofoilIdx < Num; AerofoilIdx++) {
        Aerofoil& Foil = vehicle.GetAerofoil(AerofoilIdx);
        const SimVec3 LocalForce = Foil.GetForce(state.world, VelocityLocal[AerofoilIdx] * CmToMScaling(),
                                                 CmToM(Altitude), DeltaTime);
        const SimVec3 WorldForce = pose_transform_vector(state.world, LocalForce);
        // AGES: deviation from 5.9: only the centre-of-lift shift is in metres.
        const SimVec3 Offset = Foil.Setup().Offset;
        const SimVec3 Lift = Offset + (Foil.GetCenterOfLiftOffset() - Offset) * MToCmScaling();
        forces.AddForceAtPosition(WorldForce * MToCmScaling(), pose_transform_position(state.world, Lift));
    }
}

void WheeledSimulation::ApplyThrustForces(float DeltaTime)
{
    for (int32_t ThrusterIdx = 0; ThrusterIdx < vehicle.Thrusters.Num(); ThrusterIdx++) {
        ThrustSim& Thruster = vehicle.GetThruster(ThrusterIdx);

        SimVec3 COM_Offset = state.local_com;
        COM_Offset.z = 0.0f;
        Thruster.SetWorldVelocity(state.velocity);

        Thruster.Simulate(DeltaTime);
        const SimVec3 ThrustWorldLocation =
            pose_transform_position(state.world, Thruster.GetThrustLocation() + COM_Offset);
        forces.AddForceAtPosition(pose_transform_vector(state.world, Thruster.GetThrustForce()), ThrustWorldLocation);
    }
}

void WheeledSimulation::ApplyTorqueControl(float DeltaTime, const ControlInputs& Inputs)
{
    if (!vehicle.HasTorqueControlSetup()) return;

    SimVec3 TotalTorque = zero_vector();
    const bool bTorque = vehicle.GetTorqueControl().Setup().Enabled;
    const bool bTarget =
        vehicle.HasTargetRotationControlSetup() && vehicle.GetTargetRotationControl().Setup().Enabled;

    // AGES: deviation from 5.9: target rotation also runs when only its own
    // Enabled flag is set (the source tests only the torque control's).
    if (vehicle.HasTargetRotationControlSetup() && (bTorque || bTarget)) {
        const TargetRotationControlConfig& Target = vehicle.GetTargetRotationControl().Setup();

        const float RollMaxAngleRadians = DegToRad(Target.RollMaxAngle);
        const float PitchMaxAngleRadians = DegToRad(Target.PitchMaxAngle);
        const float Speed = min(CmToM(state.forward_speed), 20.0f); // cap here

        float TargetRoll = 0.f;
        if (Target.bRollVsSpeedEnabled) {
            if ((vehicle.Wheels.Num() > 0) && vehicle.Wheels[0].InContact()) {
                TargetRoll = Inputs.SteeringInput * Target.RollControlScaling * (Speed * Speed) * DeltaTime * 60.0f;
            }
        } else {
            TargetRoll = Inputs.SteeringInput * Target.RollControlScaling;
        }

        const SimVec3 Rt = state.right * max(min(TargetRoll, RollMaxAngleRadians), -RollMaxAngleRadians);
        const SimVec3 Pt = state.forward
            * max(min(Inputs.PitchInput * Target.PitchControlScaling, PitchMaxAngleRadians), -PitchMaxAngleRadians);

        SimVec3 TargetUp = vec3(0.f, 0.f, 1.f) + Rt + Pt;
        normalize(TargetUp);

        SimVec3 Axis;
        float Angle;
        quat_to_axis_angle(quat_find_between_normals(state.up, TargetUp), &Axis, &Angle);
        float Strength = (Angle * Target.RotationStiffness - dot(state.angular_velocity, Axis) * Target.RotationDamping);
        Strength = clamp(Strength, -Target.MaxAccel, Target.MaxAccel);
        const SimVec3 AirControlTorque = Axis * Strength;

        const float RollAirControl = dot(AirControlTorque, state.forward);
        const float PitchAirControl = dot(AirControlTorque, state.right);
        const float YawAirControl = dot(AirControlTorque, state.up);

        TotalTorque = RollAirControl * state.forward * Target.AutoCentreRollStrength
            + YawAirControl * state.up * Target.AutoCentreYawStrength
            + PitchAirControl * state.right * Target.AutoCentrePitchStrength;
    }

    if (bTorque) {
        const TorqueControlConfig& Torque = vehicle.GetTorqueControl().Setup();

        TotalTorque -= state.forward * Inputs.RollInput * Torque.RollTorqueScaling;
        TotalTorque += state.right * Inputs.PitchInput * Torque.PitchTorqueScaling;
        TotalTorque += state.up * Inputs.YawInput * Torque.YawTorqueScaling;
        TotalTorque += state.up * Inputs.RollInput * Torque.YawFromRollTorqueScaling;

        // slowing rotation effect
        TotalTorque -= state.angular_velocity * Torque.RotationDamping;
    }

    forces.AddTorqueInRadians(TotalTorque, true);

    if (vehicle.HasStabilizeControlSetup() && vehicle.GetStabilizeControl().Setup().Enabled) {
        const StabilizeControlConfig& Stabilize = vehicle.GetStabilizeControl().Setup();
        // AGES: kept as in 5.9: not scaled by mass.
        SimVec3 CorrectionalForce;
        CorrectionalForce.x = -Stabilize.PositionHoldXY * state.velocity.x / DeltaTime;
        CorrectionalForce.y = -Stabilize.PositionHoldXY * state.velocity.y / DeltaTime;
        CorrectionalForce.z = -Stabilize.AltitudeHoldZ * state.velocity.z / DeltaTime;
        forces.AddForce(CorrectionalForce);
    }
}

bool WheeledSimulation::IsWheelSpinning() const
{
    for (int32_t I = 0; I < vehicle.Wheels.Num(); I++) {
        if (vehicle.Wheels[I].IsSlipping()) return true;
    }
    return false;
}

void WheeledSimulation::ProcessMechanicalSimulation(float DeltaTime)
{
    if (!vehicle.HasEngine() || !vehicle.HasTransmission()) return;

    EngineSim& PEngine = vehicle.GetEngine();
    TransmissionSim& PTransmission = vehicle.GetTransmission();

    float WheelRPM = 0;
    for (int32_t I = 0; I < vehicle.Wheels.Num(); I++) {
        // AGES: kept as in 5.9: the last driven wheel's speed, not an average.
        if (vehicle.Wheels[I].EngineEnabled) WheelRPM = abs(vehicle.Wheels[I].GetWheelRPM());
    }

    const float WheelSpeedRPM = abs(PTransmission.GetEngineRPMFromWheelRPM(WheelRPM));
    PEngine.SetEngineRPM(PTransmission.IsOutOfGear(), PTransmission.GetEngineRPMFromWheelRPM(WheelRPM));
    PEngine.Simulate(DeltaTime);

    PTransmission.SetEngineRPM(PEngine.GetEngineRPM()); // needs engine RPM to decide when to change gear
    PTransmission.SetAllowedToChangeGear(!state.bVehicleInAir && !IsWheelSpinning());
    PTransmission.Simulate(DeltaTime);

    float TransmissionTorque = PTransmission.GetTransmissionTorque(PEngine.GetEngineTorque());
    if (WheelSpeedRPM > PEngine.Setup().MaxRPM) TransmissionTorque = 0.f;

    // apply drive torque to wheels
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        WheelSim& PWheel = vehicle.Wheels[WheelIdx];
        if (PWheel.Setup().EngineEnabled) {
            PWheel.SetDriveTorque(TorqueMToCm(TransmissionTorque) * PWheel.Setup().TorqueRatio);
        } else {
            PWheel.SetDriveTorque(0.f);
        }
    }
}

void WheeledSimulation::ApplySuspensionForces(float DeltaTime)
{
    float SusForces[AGES_VEHICLE_MAX_WHEELS] = {};
    const int32_t Num = vehicle.Suspension.Num();

    for (int32_t WheelIdx = 0; WheelIdx < Num; WheelIdx++) {
        WheelState& W = wheels[WheelIdx];
        WheelSim& PWheel = vehicle.Wheels[WheelIdx];
        SuspensionSim& PSuspension = vehicle.Suspension[WheelIdx];

        if (PWheel.InContact()) {
            PSuspension.SetSuspensionLength(W.hit.distance, PWheel.GetEffectiveRadius());
            PSuspension.SetLocalVelocity(W.local_velocity);
            PSuspension.Simulate(DeltaTime);

            float ForceMagnitude = PSuspension.GetSuspensionForce();
            const SimVec3 SuspensionForceVector = state.up * ForceMagnitude;
            // AGES: kept as in 5.9: the offset is added in world space. The
            // force is always applied here (no constraint suspension).
            const SimVec3 SusApplicationPoint = W.world_location + PSuspension.Setup().SuspensionForceOffset;
            forces.AddForceAtPosition(SuspensionForceVector, SusApplicationPoint);
            W.contact_force += SuspensionForceVector;

            ForceMagnitude = PSuspension.Setup().WheelLoadRatio * ForceMagnitude
                + (1.f - PSuspension.Setup().WheelLoadRatio) * PSuspension.Setup().RestingForce;
            PWheel.SetWheelLoadForce(ForceMagnitude);
            PWheel.SetMassPerWheel(state.mass / static_cast<float>(vehicle.Wheels.Num()));
            SusForces[WheelIdx] = ForceMagnitude;
        } else {
            PSuspension.SetSuspensionLength(PSuspension.GetTraceLength(PWheel.GetEffectiveRadius()),
                                            PWheel.Setup().WheelRadius);
            PWheel.SetWheelLoadForce(0.f);
        }
    }

    for (int32_t AxleIdx = 0; AxleIdx < vehicle.Axles.Num(); AxleIdx++) {
        const AxleConfig& Axle = vehicle.Axles[AxleIdx].Setup;
        //#todo (source): only works with 2 wheels on an axle at present
        if (Axle.WheelIndex.Num() != 2) continue;
        const uint16_t A = Axle.WheelIndex[0];
        const uint16_t B = Axle.WheelIndex[1];

        const float ForceDiffOnAxleF = SusForces[A] - SusForces[B];
        const SimVec3 ForceVector0 = state.up * ForceDiffOnAxleF * Axle.RollbarScaling;
        const SimVec3 ForceVector1 = state.up * ForceDiffOnAxleF * -Axle.RollbarScaling;
        forces.AddForceAtPosition(ForceVector0,
                                  wheels[A].world_location + vehicle.Suspension[A].Setup().SuspensionForceOffset);
        forces.AddForceAtPosition(ForceVector1,
                                  wheels[B].world_location + vehicle.Suspension[B].Setup().SuspensionForceOffset);
    }
}

void WheeledSimulation::ProcessSteering(const ControlInputs& Inputs)
{
    SteeringSim& PSteering = vehicle.GetSteering();
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        WheelSim& PWheel = vehicle.Wheels[WheelIdx];
        if (PWheel.SteeringEnabled) {
            const float SpeedScale = PSteering.GetSteeringFromVelocity(CmSToMPH(state.forward_speed));
            const float WheelSide = vehicle.Suspension[WheelIdx].GetLocalRestingPosition().y;
            PWheel.SetSteeringAngle(PSteering.GetSteeringAngle(Inputs.SteeringInput * SpeedScale,
                                                               PWheel.MaxSteeringAngle, WheelSide));
        } else {
            PWheel.SetSteeringAngle(0.0f);
        }
    }
}

void WheeledSimulation::ApplyWheelFrictionForces(float DeltaTime)
{
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        WheelSim& PWheel = vehicle.Wheels[WheelIdx];
        WheelState& W = wheels[WheelIdx];

        if (PWheel.InContact()) {
            PWheel.SetSurfaceFriction(W.hit.friction);

            // take into account steering angle
            const SimQuat Steering = quat_from_axis_angle(vec3(0.f, 0.f, 1.f), DegToRad(PWheel.SteeringAngle));
            PWheel.SetVehicleGroundSpeed(quat_unrotate(Steering, W.local_velocity));
            PWheel.Simulate(DeltaTime);

            const SimVec3 FrictionForceLocal = quat_rotate(Steering, PWheel.GetForceFromFriction());

            const SimVec3 GroundZVector = W.hit.normal;
            const SimVec3 GroundXVector = cross(state.right, GroundZVector);
            const SimVec3 GroundYVector = cross(GroundZVector, GroundXVector);
            const SimVec3 FrictionForceVector = GroundXVector * FrictionForceLocal.x
                + GroundYVector * FrictionForceLocal.y + GroundZVector * FrictionForceLocal.z;

            forces.AddForceAtPosition(FrictionForceVector,
                                      vehicle.bLegacyWheelFrictionPosition ? W.world_location : W.hit.position);
            W.contact_force += FrictionForceVector;
        } else {
            PWheel.SetVehicleGroundSpeed(zero_vector());
            PWheel.SetWheelLoadForce(0.f);
            PWheel.Simulate(DeltaTime);
        }
    }
}

void WheeledSimulation::FillOutputState(SimWheelOut* out)
{
    for (int32_t WheelIdx = 0; WheelIdx < vehicle.Wheels.Num(); WheelIdx++) {
        const WheelSim& PWheel = vehicle.Wheels[WheelIdx];
        SuspensionSim& PSuspension = vehicle.Suspension[WheelIdx];
        const WheelState& W = wheels[WheelIdx];
        SimWheelOut& O = out[WheelIdx];
        O = SimWheelOut{};

        const float SuspensionOffset = PSuspension.GetSuspensionOffset(); // once per step
        const float SteeringAngle = PWheel.GetSteeringAngle();
        float Angle = PWheel.GetAngularPosition();
        // AGES: wheel animation (VehicleAnimationInstance): spin, then steer,
        // moved along the suspension axis.
        O.local.rot = quat_mul(quat_from_axis_angle(vec3(0.f, 0.f, 1.f), DegToRad(SteeringAngle)),
                               quat_from_axis_angle(vec3(0.f, 1.f, 0.f), Angle));
        O.local.pos = PSuspension.GetLocalRestingPosition() - PSuspension.Setup().SuspensionAxis * SuspensionOffset;

        const bool bContact = PWheel.InContact();
        if (bContact) O.contact_point = W.hit.position;
        O.contact_force = W.contact_force;
        O.skid_normal = get_safe_normal(W.world_velocity);
        O.steering_angle = SteeringAngle;
        if (Angle < 0.f) Angle += kTwoPi;
        O.angular_position = Angle >= 0.f && Angle < kTwoPi ? Angle : 0.f;
        O.angular_velocity = PWheel.GetAngularVelocity();
        O.suspension_offset = SuspensionOffset;
        O.spring_force = bContact ? PSuspension.GetSuspensionForce() : 0.f;
        O.normalized_suspension_length = PSuspension.GetNormalizedLength();
        O.slip_angle = PWheel.GetSlipAngle();
        O.slip_magnitude = PWheel.GetSlipMagnitude();
        O.skid_magnitude = PWheel.GetSkidMagnitude();
        O.drive_torque = TorqueCmToM(PWheel.GetDriveTorque());
        O.brake_torque = TorqueCmToM(PWheel.GetBrakeTorque());
        O.load = PWheel.GetWheelLoadForce();

        if (bContact) O.flags |= AGES_VEHICLE_WHEEL_STATE_IN_CONTACT;
        if (PWheel.IsSlipping()) O.flags |= AGES_VEHICLE_WHEEL_STATE_SLIPPING;
        if (PWheel.IsSkidding()) O.flags |= AGES_VEHICLE_WHEEL_STATE_SKIDDING;
        if (PWheel.IsABSActivated()) O.flags |= AGES_VEHICLE_WHEEL_STATE_ABS_ACTIVE;
        if (PWheel.bEngineBraking) O.flags |= AGES_VEHICLE_WHEEL_STATE_ENGINE_BRAKING;
        // AGES: the wheel model's locked condition (braking beyond the grip).
        if (bContact && PWheel.bClipping && !PWheel.bEngineBraking && PWheel.BrakeTorque > abs(PWheel.DriveTorque)) {
            O.flags |= AGES_VEHICLE_WHEEL_STATE_LOCKED;
        }
        O.surface = W.bBlockingHit ? W.hit.surface : 0u;
    }
}

} // namespace vehicle
} // namespace ages
