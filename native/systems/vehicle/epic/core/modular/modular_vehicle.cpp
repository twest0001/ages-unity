// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/SimModule/
//   {SimModuleTree,SimulationModuleBase,TorqueSimModule,EngineModule,ClutchModule,TransmissionModule,AxleModule,
//   WheelModule,ChassisModule,MotorModule,ThrusterModule,AerofoilModule}.cpp
//   and Engine/Plugins/Experimental/ChaosModularVehicle/Source/ChaosModularVehicleEngine/Private/ChaosModularVehicle/SuspensionSimModule.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/modular/modular_vehicle.hpp"

namespace ages {
namespace vehicle {
namespace modular {

namespace {

template <typename T>
const T& SetupOf(const Module& M)
{
    return *static_cast<const T*>(M.Setup);
}

} // namespace

void ModularVehicle::Reset()
{
    Count = 0;
    ForceCount = 0;
}

int32_t ModularVehicle::AddModule(EModule Type, const void* Setup, int32_t Parent, const SimPose& Local)
{
    if (Setup == nullptr || Count >= kMaxModules || Parent < kNoModule || Parent >= Count) {
        return kNoModule;
    }
    Module& M = Modules[Count];
    M = Module();
    M.Type = Type;
    M.Setup = Setup;
    M.Parent = Parent;
    M.Local = Local;
    return Count++;
}

#define AGES_MODULAR_ADD(SettingsType, Kind)                                                          \
    int32_t ModularVehicle::Add(const SettingsType* Setup, int32_t Parent, const SimPose& Local)      \
    {                                                                                                 \
        return AddModule(EModule::Kind, Setup, Parent, Local);                                        \
    }
AGES_MODULAR_ADD(ChassisSettings, Chassis)
AGES_MODULAR_ADD(EngineSettings, Engine)
AGES_MODULAR_ADD(ClutchSettings, Clutch)
AGES_MODULAR_ADD(TransmissionSettings, Transmission)
AGES_MODULAR_ADD(AxleSettings, Axle)
AGES_MODULAR_ADD(WheelSettings, Wheel)
AGES_MODULAR_ADD(SuspensionSettings, Suspension)
AGES_MODULAR_ADD(MotorSettings, Motor)
AGES_MODULAR_ADD(ThrusterSettings, Thruster)
AGES_MODULAR_ADD(AerofoilSettings, Aerofoil)
#undef AGES_MODULAR_ADD

bool ModularVehicle::LinkSuspension(int32_t Suspension, int32_t Wheel)
{
    if (!Is(Suspension, EModule::Suspension) || !Is(Wheel, EModule::Wheel)) {
        return false;
    }
    Modules[Suspension].LinkedWheel = Wheel;
    return true;
}

void ModularVehicle::SetBodyState(const SimVec3& LinearVelocity, const SimVec3& AngularVelocity,
                                  const SimVec3& CenterOfMass)
{
    for (int32_t Index = 0; Index < Count; ++Index) {
        Module& M = Modules[Index];
        const SimVec3 Arm = M.Local.pos - CenterOfMass;
        SimVec3 Velocity = LinearVelocity + cross(AngularVelocity, Arm);
        if (M.Type == EModule::Wheel) {
            Velocity -= M.GroundVelocity;
        }
        M.LocalLinearVelocity = pose_inverse_transform_vector(M.Local, Velocity);
        M.LocalAngularVelocity = pose_inverse_transform_vector(M.Local, AngularVelocity);
    }
}

void ModularVehicle::SetSpringLength(int32_t Suspension, float InLength)
{
    if (!Is(Suspension, EModule::Suspension)) {
        return;
    }
    Module& M = Modules[Suspension];
    M.SpringDisplacement = SetupOf<SuspensionSettings>(M).MaxLength - max(0.f, InLength);
}

float ModularVehicle::GetSpringLength(int32_t Suspension) const
{
    if (!Is(Suspension, EModule::Suspension)) {
        return 0.f;
    }
    const Module& M = Modules[Suspension];
    return -(SetupOf<SuspensionSettings>(M).MaxLength - M.SpringDisplacement);
}

SimVec3 ModularVehicle::GetSuspensionMovement(int32_t Suspension) const
{
    if (!Is(Suspension, EModule::Suspension)) {
        return zero_vector();
    }
    const SuspensionSettings& S = SetupOf<SuspensionSettings>(Modules[Suspension]);
    return -S.SuspensionAxis * (S.MaxRaise + GetSpringLength(Suspension));
}

void ModularVehicle::GetTraceEndpoints(int32_t Suspension, const SimPose& BodyTransform, const SimVec3& Velocity,
                                       float WheelRadius, float DeltaTime, float TimeDilation, SimVec3& OutStart,
                                       SimVec3& OutEnd) const
{
    if (!Is(Suspension, EModule::Suspension)) {
        OutStart = OutEnd = zero_vector();
        return;
    }
    const Module& M = Modules[Suspension];
    const SuspensionSettings& S = SetupOf<SuspensionSettings>(M);
    const SimVec3 WorldLocation = pose_transform_position(BodyTransform, M.Local.pos);
    const SimVec3 WorldDirection = pose_transform_vector(BodyTransform, S.SuspensionAxis);

    SimVec3 MovementExpansion = zero_vector();
    const float Dilation = max(TimeDilation, kSmallNumber);
    if (Dilation < 1.0f) {
        const float Amount = abs(dot(WorldDirection, Velocity));
        MovementExpansion += WorldDirection * (Amount * DeltaTime / Dilation);
    }
    OutStart = WorldLocation - WorldDirection * S.MaxRaise;
    OutEnd = WorldLocation + WorldDirection * (S.MaxDrop + WheelRadius) + MovementExpansion;
}

float ModularVehicle::GetGearRatio(int32_t Transmission, int32_t Gear) const
{
    if (!Is(Transmission, EModule::Transmission)) {
        return 0.f;
    }
    const TransmissionSettings& S = SetupOf<TransmissionSettings>(Modules[Transmission]);
    // AGES: the counts are also bounded by the arrays
    const int32_t Forward = min(S.NumForwardRatios, static_cast<int32_t>(AGES_VEHICLE_MAX_FORWARD_GEARS));
    const int32_t Reverse = min(S.NumReverseRatios, static_cast<int32_t>(AGES_VEHICLE_MAX_REVERSE_GEARS));
    Gear = clamp(Gear, -Reverse, Forward);
    if (Gear > 0) {
        return S.ForwardRatios[Gear - 1] * S.FinalDriveRatio;
    }
    if (Gear < 0) {
        return -S.ReverseRatios[-Gear - 1] * S.FinalDriveRatio;
    }
    return 0.f; // neutral
}

void ModularVehicle::SetGear(int32_t Transmission, int32_t Gear, bool Immediate)
{
    if (!Is(Transmission, EModule::Transmission)) {
        return;
    }
    Module& M = Modules[Transmission];
    const TransmissionSettings& S = SetupOf<TransmissionSettings>(M);
    M.TargetGear = clamp(Gear, -S.NumReverseRatios, S.NumForwardRatios);
    if (M.TargetGear != M.CurrentGear) {
        if (Immediate || S.GearChangeTime == 0.f) {
            M.CurrentGear = M.TargetGear;
        } else {
            M.CurrentGear = 0; // through neutral for GearChangeTime
            M.CurrentGearChangeTime = S.GearChangeTime;
        }
    }
}

void ModularVehicle::TransmitTorque(int32_t Index, float PushedTorque, float BrakeTorque, float GearingRatio,
                                    float ClutchSlip)
{
    if (!(abs(GearingRatio) > kSmallNumber)) {
        return;
    }
    Module& Self = Modules[Index];
    int32_t NumChildren = 0;
    for (int32_t Child = Index + 1; Child < Count; ++Child) {
        if (Modules[Child].Parent == Index) ++NumChildren;
    }

    // AGES: kept as in 5.9: cleared "before summing from the children", and
    // nothing is summed into it.
    Self.LoadTorque = 0.f;
    Self.BrakingTorque = BrakeTorque;

    float AverageChildVelocity = 0.0f;
    int32_t NumVelocities = 0;
    for (int32_t Child = Index + 1; Child < Count; ++Child) {
        Module& C = Modules[Child];
        // no transfer between two modules of one kind (wheel to wheel)
        if (C.Parent != Index || C.Type == Self.Type || !C.IsTorqueModule()) {
            continue;
        }
        // AGES: kept as in 5.9: split by the number of all children, torque or not
        C.DriveTorque = PushedTorque * GearingRatio * ClutchSlip / static_cast<float>(NumChildren);
        Self.BrakingTorque += C.BrakingTorque * ClutchSlip;
        AverageChildVelocity += C.AngularVelocity * GearingRatio;
        ++NumVelocities;
    }

    if (NumVelocities > 0) {
        const float DiffVelocity =
            (AverageChildVelocity / static_cast<float>(NumVelocities)) - Self.AngularVelocity;
        Self.AngularVelocity += DiffVelocity * ClutchSlip;
    }

    Self.BrakingTorque /= abs(GearingRatio);
}

void ModularVehicle::IntegrateAngularVelocity(Module& M, float DeltaTime, float Inertia, float MaxRotationVel)
{
    // AGES: guard; the source divides by whatever inertia it is given
    if (!(Inertia > kSmallNumber)) {
        return;
    }
    M.AngularVelocity += ((M.DriveTorque + M.LoadTorque) * DeltaTime) / Inertia;

    // braking resists either direction of spin and does not reverse it
    if (M.AngularVelocity > 0.0f) {
        M.AngularVelocity -= (M.BrakingTorque * DeltaTime) / Inertia;
        if (M.AngularVelocity < 0.0f) M.AngularVelocity = 0.0f;
    } else {
        M.AngularVelocity += (M.BrakingTorque * DeltaTime) / Inertia;
        if (M.AngularVelocity > 0.0f) M.AngularVelocity = 0.0f;
    }

    M.AngularVelocity = clamp(M.AngularVelocity, -MaxRotationVel, MaxRotationVel);

    M.AngularPosition += M.AngularVelocity * DeltaTime;
    float ExcessRotations = 0.f;
    modf(M.AngularPosition / kTwoPi, &ExcessRotations);
    M.AngularPosition -= ExcessRotations * kTwoPi;
}

void ModularVehicle::AddLocalForceAtPosition(int32_t Index, const SimVec3& Force, const SimVec3& Position)
{
    if (ForceCount >= kMaxForces) return;
    const Module& M = Modules[Index];
    ModuleForce& Out = Forces[ForceCount++];
    Out.ModuleIndex = Index;
    Out.IsTorque = false;
    Out.Force = pose_transform_vector(M.Local, Force);
    Out.Position = M.Local.pos + Position;
}

void ModularVehicle::AddLocalTorque(int32_t Index, const SimVec3& Torque)
{
    if (ForceCount >= kMaxForces) return;
    const Module& M = Modules[Index];
    ModuleForce& Out = Forces[ForceCount++];
    Out.ModuleIndex = Index;
    Out.IsTorque = true;
    Out.Force = pose_transform_vector(M.Local, Torque);
    Out.Position = M.Local.pos;
}

void ModularVehicle::Simulate(float DeltaTime, const Controls& Inputs, ETreeOrder Order)
{
    ForceCount = 0;
    // AGES: guard; the source divides by DeltaTime in the wheel
    if (!(DeltaTime > kSmallNumber)) {
        return;
    }

    if (Order == ETreeOrder::LeafFirstBFS) {
        int32_t Queue[kMaxModules];
        int32_t Tail = 0;
        for (int32_t Index = 0; Index < Count; ++Index) {
            if (Modules[Index].Parent == kNoModule) Queue[Tail++] = Index;
        }
        for (int32_t Head = 0; Head < Tail; ++Head) {
            for (int32_t Child = Queue[Head] + 1; Child < Count; ++Child) {
                if (Modules[Child].Parent == Queue[Head]) Queue[Tail++] = Child;
            }
        }
        while (Tail > 0) {
            SimulateModule(Queue[--Tail], DeltaTime, Inputs);
        }
        return;
    }

    for (int32_t Index = 0; Index < Count; ++Index) {
        if (Modules[Index].Parent == kNoModule) {
            SimulateSubtree(Index, DeltaTime, Inputs, Order);
        }
    }
}

// Depth is bounded by kMaxModules: a child's index is above its parent's.
void ModularVehicle::SimulateSubtree(int32_t Index, float DeltaTime, const Controls& Inputs, ETreeOrder Order)
{
    if (Order == ETreeOrder::RootFirst) {
        SimulateModule(Index, DeltaTime, Inputs);
    }
    for (int32_t Child = Index + 1; Child < Count; ++Child) {
        if (Modules[Child].Parent == Index) {
            SimulateSubtree(Child, DeltaTime, Inputs, Order);
        }
    }
    if (Order == ETreeOrder::LeafFirst) {
        SimulateModule(Index, DeltaTime, Inputs);
    }
}

void ModularVehicle::SimulateModule(int32_t Index, float DeltaTime, const Controls& Inputs)
{
    if (!Modules[Index].Enabled) {
        return;
    }
    switch (Modules[Index].Type) {
    case EModule::Chassis: SimulateChassis(Index); break;
    case EModule::Engine: SimulateEngine(Index, DeltaTime, Inputs); break;
    case EModule::Clutch: SimulateClutch(Index, Inputs); break;
    case EModule::Transmission: SimulateTransmission(Index, DeltaTime, Inputs); break;
    case EModule::Axle: SimulateAxle(Index, DeltaTime); break;
    case EModule::Wheel: SimulateWheel(Index, DeltaTime, Inputs); break;
    case EModule::Suspension: SimulateSuspension(Index, DeltaTime); break;
    case EModule::Motor: SimulateMotor(Index, DeltaTime, Inputs); break;
    case EModule::Thruster: SimulateThruster(Index, Inputs); break;
    case EModule::Aerofoil: SimulateAerofoil(Index, Inputs); break;
    }
}

void ModularVehicle::SimulateEngine(int32_t Index, float DeltaTime, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const EngineSettings& S = SetupOf<EngineSettings>(M);
    const float EngineIdleSpeed = RPMToOmega(S.IdleRPM);
    const float MaxEngineSpeed = RPMToOmega(S.MaxRPM);

    float RPM = M.GetRPM();
    float Torque = 0.f;
    // no torque at the limiter
    if (!(abs(RPM - S.MaxRPM) < 1.0f) && S.MaxRPM != 0.f) {
        RPM = clamp(RPM, S.IdleRPM, S.MaxRPM);
        Torque = S.TorqueCurve.GetValue(RPM, S.MaxRPM, S.MaxTorque);
    }
    M.DriveTorque = Inputs.Throttle * Torque;

    M.BrakingTorque = M.DriveTorque < kSmallNumber ? S.EngineBrakeEffect : 0.0f;

    TransmitTorque(Index, M.DriveTorque, M.BrakingTorque);
    IntegrateAngularVelocity(M, DeltaTime, S.EngineInertia);

    M.AngularVelocity = clamp(M.AngularVelocity, -MaxEngineSpeed, MaxEngineSpeed);
    // the engine does not stall
    if (M.AngularVelocity < EngineIdleSpeed) {
        M.AngularVelocity = EngineIdleSpeed;
    }
}

void ModularVehicle::SimulateClutch(int32_t Index, const Controls& Inputs)
{
    Module& M = Modules[Index];
    M.ClutchValue = (1.0f - Inputs.Clutch) * SetupOf<ClutchSettings>(M).ClutchStrength;

    int32_t FirstChild = kNoModule;
    for (int32_t Child = Index + 1; Child < Count && FirstChild == kNoModule; ++Child) {
        if (Modules[Child].Parent == Index) FirstChild = Child;
    }
    // AGES: the source casts parent and first child to torque modules unchecked
    if (M.Parent == kNoModule || FirstChild == kNoModule || !Modules[M.Parent].IsTorqueModule()
        || !Modules[FirstChild].IsTorqueModule()) {
        return;
    }
    Module& Parent = Modules[M.Parent];
    Module& Child = Modules[FirstChild];
    const float AngularVelocityDifference = Parent.AngularVelocity - Child.AngularVelocity;

    Parent.AngularVelocity += -AngularVelocityDifference * 0.1f;
    Child.AngularVelocity += AngularVelocityDifference * 0.1f;

    TransmitTorque(Index, M.DriveTorque, 0.0f, 1.0f, M.ClutchValue);
}

void ModularVehicle::SimulateTransmission(int32_t Index, float DeltaTime, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const TransmissionSettings& S = SetupOf<TransmissionSettings>(M);

    if (S.AutoReverse) {
        if (Inputs.Reverse != 0.f) {
            if (M.TargetGear > 0) M.TargetGear = -1;
        } else {
            if (M.TargetGear < 0) M.TargetGear = 1;
        }
    }

    if (S.Automatic) {
        if (!M.AllowedToChangeGear) {
            M.GearHysteresisTimer -= DeltaTime;
            if (M.GearHysteresisTimer <= 0.0f) M.AllowedToChangeGear = true;
        }

        if (M.CurrentGear == M.TargetGear && M.AllowedToChangeGear) {
            if (M.CurrentGear == 0) {
                SetGear(Index, M.TargetGear + 1);
            }

            const float EngineRPM = M.GetRPM();
            if (EngineRPM >= S.ChangeUpRPM) {
                if (M.CurrentGear > 0) {
                    SetGear(Index, M.TargetGear + 1);
                    M.AllowedToChangeGear = false;
                    M.GearHysteresisTimer = S.GearHysteresisTime;
                } else {
                    SetGear(Index, M.TargetGear - 1);
                }
            } else if (EngineRPM <= S.ChangeDownRPM && abs(M.CurrentGear) > 1) {
                if (M.CurrentGear > 0) {
                    SetGear(Index, M.TargetGear - 1);
                } else {
                    SetGear(Index, M.TargetGear + 1);
                }
            }
        }
    } else {
        // AGES: kept as in 5.9: a held change input shifts again on every step
        if (Inputs.ChangeUp != 0.f) {
            SetGear(Index, M.TargetGear + 1);
        } else if (Inputs.ChangeDown != 0.f) {
            SetGear(Index, M.TargetGear - 1);
        }
    }

    if (M.CurrentGear != M.TargetGear) {
        M.CurrentGearChangeTime -= DeltaTime;
        if (M.CurrentGearChangeTime <= 0.f) {
            M.CurrentGearChangeTime = 0.f;
            M.CurrentGear = M.TargetGear;
        }
    }

    const float GearRatio = GetGearRatio(Index, M.CurrentGear);
    if (abs(GearRatio) > kSmallNumber) {
        TransmitTorque(Index, M.DriveTorque, 0.0f, GearRatio);
    }
}

void ModularVehicle::SimulateAxle(int32_t Index, float DeltaTime)
{
    Module& M = Modules[Index];
    TransmitTorque(Index, M.DriveTorque, 0.0f);
    IntegrateAngularVelocity(M, DeltaTime, SetupOf<AxleSettings>(M).AxleInertia);
}

void ModularVehicle::SimulateWheel(int32_t Index, float DeltaTime, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const WheelSettings& S = SetupOf<WheelSettings>(M);
    // AGES: guard; the source divides by the radius and inertia
    if (!(S.Radius > kSmallNumber)) {
        return;
    }

    const float Re = S.Radius;
    const float K = 0.4f;
    const float TorqueScaling = 1.0f;
    const float TractionControlAndABSScaling = 0.98f;

    const float HandbrakeTorque = S.HandbrakeEnabled ? Inputs.Handbrake * S.HandbrakeTorque : 0.0f;
    M.SteerAngleDegrees = S.SteeringEnabled ? Inputs.Steering * S.MaxSteeringAngle : 0.0f;
    M.BrakeTorque = Inputs.Brake * S.MaxBrakeTorque + HandbrakeTorque;
    M.LoadTorque = 0.0f;
    M.ForceFromFriction = zero_vector();
    M.GroundReaction = zero_vector();
    float TorqueFromGroundInteraction = 0.0f;
    float AvailableGrip = 0.0f;

    if (S.AutoHandbrakeEnabled && M.LocalLinearVelocity.x < S.AutoHandbrakeVelocityThreshold
        && Inputs.Brake < kSmallNumber && Inputs.Throttle < kSmallNumber) {
        M.BrakeTorque = S.HandbrakeTorque;
    }

    M.TouchingGround = M.ForceIntoSurface > kSmallNumber;
    if (M.TouchingGround) {
        const SimQuat SteeringRotator = quat_from_axis_angle(vec3(0.f, 0.f, 1.f), rad(M.SteerAngleDegrees));
        const SimVec3 Vel = quat_unrotate(SteeringRotator, M.LocalLinearVelocity);

        SimVec3 LocalWheelVelocity = !S.AxisY ? Vel : vec3(Vel.y, Vel.x, Vel.z);
        if (S.ReverseDirection) LocalWheelVelocity = -LocalWheelVelocity;

        const float GroundAngularVelocity = LocalWheelVelocity.x / Re;
        const float Delta = GroundAngularVelocity - M.AngularVelocity;
        TorqueFromGroundInteraction = Delta * S.WheelInertia / DeltaTime;

        M.SlipAngle = VehicleUtility::CalculateSlipAngle(LocalWheelVelocity.y, LocalWheelVelocity.x);

        float AppliedLinearDriveForce = M.DriveTorque / Re;
        float AppliedLinearBrakeForce = abs(M.BrakeTorque) / Re;

        AvailableGrip = M.ForceIntoSurface * M.SurfaceFriction * S.FrictionMultiplier;

        float FinalLongitudinalForce = 0.f;
        float FinalLateralForce = 0.f;

        // the brake overrides the throttle
        const bool Braking = M.BrakeTorque > abs(M.DriveTorque);

        if (S.ABSEnabled && Braking && abs(AppliedLinearBrakeForce) > AvailableGrip) {
            const float Sign = AppliedLinearBrakeForce > 0.0f ? 1.0f : -1.0f;
            AppliedLinearBrakeForce = AvailableGrip * TractionControlAndABSScaling * Sign;
        }

        if (S.TractionControlEnabled && !Braking && abs(AppliedLinearDriveForce) > AvailableGrip) {
            const float Sign = AppliedLinearDriveForce > 0.0f ? 1.0f : -1.0f;
            AppliedLinearDriveForce = AvailableGrip * TractionControlAndABSScaling * Sign;
        }

        if (Braking) {
            // oppose the direction of travel, never beyond stopping this step
            const float ForceRequiredToBringToStop = M.MassPerWheel * K * (LocalWheelVelocity.x) / DeltaTime;
            FinalLongitudinalForce = clamp(AppliedLinearBrakeForce, -abs(ForceRequiredToBringToStop),
                                           abs(ForceRequiredToBringToStop));
            if (LocalWheelVelocity.x > 0.0f) FinalLongitudinalForce = -FinalLongitudinalForce;
        } else {
            FinalLongitudinalForce = AppliedLinearDriveForce;
        }

        const float ForceRequiredToBringToStop = (M.MassPerWheel * K * LocalWheelVelocity.y) / DeltaTime;

        if (S.LateralSlipGraph.IsEmpty()) {
            FinalLateralForce = abs(M.SlipAngle) * S.CorneringStiffness;
        } else {
            FinalLateralForce = S.LateralSlipGraph.EvaluateY(RadToDeg(M.SlipAngle)) * S.LateralSlipGraphMultiplier;
        }

        if (FinalLateralForce > abs(ForceRequiredToBringToStop)) {
            FinalLateralForce = abs(ForceRequiredToBringToStop);
        }
        if (LocalWheelVelocity.y > 0.0f) FinalLateralForce = -FinalLateralForce;

        const float LengthSquared =
            FinalLongitudinalForce * FinalLongitudinalForce + FinalLateralForce * FinalLateralForce;
        if (LengthSquared > 0.05f) {
            const float Clip = AvailableGrip / sqrt(LengthSquared);
            if (Clip < 1.0f) {
                // less than ideal while slipping
                FinalLongitudinalForce *= Clip;
                FinalLateralForce *= Clip;
                FinalLongitudinalForce *= S.SlipModifier;
                FinalLateralForce *= S.SlipModifier;
            }
        }

        M.ForceFromFriction = !S.AxisY ? vec3(FinalLongitudinalForce, FinalLateralForce, 0.f)
                                       : vec3(FinalLateralForce, FinalLongitudinalForce, 0.f);

        // equal and opposite on whatever the wheel touches (before ReverseDirection)
        M.GroundReaction = pose_transform_vector(M.Local, quat_rotate(SteeringRotator, -M.ForceFromFriction));
        if (S.ReverseDirection) M.ForceFromFriction = -M.ForceFromFriction;

        AddLocalForceAtPosition(Index, quat_rotate(SteeringRotator, M.ForceFromFriction), S.ForceOffset);
    }

    TransmitTorque(Index, M.DriveTorque, M.BrakeTorque);

    M.DriveTorque -= AvailableGrip;
    if (M.DriveTorque < 0.0f) M.DriveTorque = 0.0f;
    M.DriveTorque *= TorqueScaling;

    M.BrakingTorque -= AvailableGrip;
    if (M.BrakingTorque < 0.0f) M.BrakingTorque = 0.0f;
    M.BrakingTorque *= TorqueScaling;

    M.LoadTorque = TorqueFromGroundInteraction;

    IntegrateAngularVelocity(M, DeltaTime, S.WheelInertia, S.MaxRotationVel);
}

// The module only loads its wheel. In the source the body is held up by a
// separate suspension constraint, which belongs to the rigid body solver.
void ModularVehicle::SimulateSuspension(int32_t Index, float DeltaTime)
{
    Module& M = Modules[Index];
    const SuspensionSettings& S = SetupOf<SuspensionSettings>(M);
    float ForceIntoSurface = 0.0f;
    if (M.SpringDisplacement > 0.f) {
        DeltaTime = max(DeltaTime, kSmallNumber);
        M.SpringSpeed = (M.LastDisplacement - M.SpringDisplacement) / DeltaTime;

        const float StiffnessForce = M.SpringDisplacement * S.SpringRate;
        const float DampingForce = M.SpringSpeed * S.SpringDamping;
        const float SuspensionForce = StiffnessForce - DampingForce;
        M.LastDisplacement = M.SpringDisplacement;

        if (SuspensionForce > 0.f) {
            ForceIntoSurface = SuspensionForce * S.SuspensionForceEffect;
        }
    }

    if (M.LinkedWheel != kNoModule) {
        Modules[M.LinkedWheel].ForceIntoSurface = ForceIntoSurface;
    }
}

void ModularVehicle::SimulateChassis(int32_t Index)
{
    const Module& M = Modules[Index];
    const ChassisSettings& S = SetupOf<ChassisSettings>(M);

    const SimVec3 VelocityMs = CmToM(M.LocalLinearVelocity);
    const float DragForceMagnitude = -size_squared(VelocityMs) * S.DensityOfMedium * 0.5f * S.AreaMetresSquared
                                     * S.DragCoefficient * MToCmScaling();
    SimVec3 ForceVector = get_safe_normal(M.LocalLinearVelocity) * DragForceMagnitude;
    ForceVector.x *= S.XAxisMultiplier;
    ForceVector.y *= S.YAxisMultiplier;
    AddLocalForceAtPosition(Index, ForceVector, zero_vector());

    const float Value = S.AngularDamping * MToCmScaling();
    AddLocalTorque(Index, M.LocalAngularVelocity * -Value);
}

void ModularVehicle::SimulateMotor(int32_t Index, float DeltaTime, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const MotorSettings& S = SetupOf<MotorSettings>(M);
    if (!(S.MaxRPM > kSmallNumber)) {
        return;
    }
    const float NormalizedRPM = M.GetRPM() / S.MaxRPM;
    float NormalizedTorque = 0.0f;
    // AGES: kept as in 5.9: at rest this takes the second branch, torque -2
    if (NormalizedRPM > 0.0f) {
        const float T = 1.0f - 2.0f * NormalizedRPM;
        NormalizedTorque = 1.0f - T * T * 0.5f;
    } else {
        const float T = 1.0f + 2.0f * NormalizedRPM;
        NormalizedTorque = -1.0f - T * T;
    }

    M.DriveTorque = NormalizedTorque * S.MaxTorque * Inputs.Throttle;

    TransmitTorque(Index, M.DriveTorque, 0.f);
    IntegrateAngularVelocity(M, DeltaTime, S.EngineInertia);
}

void ModularVehicle::SimulateThruster(int32_t Index, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const ThrusterSettings& S = SetupOf<ThrusterSettings>(M);

    M.SteerAngleDegrees = S.SteeringEnabled ? Inputs.Steering * S.MaxSteeringAngle : 0.0f;

    const float BoostEffect = Inputs.Boost * S.BoostMultiplier;
    const SimVec3 Force = S.ForceAxis * S.MaxThrustForce * Inputs.Throttle * (1.0f + BoostEffect);

    const SimQuat Steer =
        quat_from_axis_angle(S.SteeringAxis, rad(M.SteerAngleDegrees) * S.SteeringForceEffect);
    AddLocalForceAtPosition(Index, quat_rotate(Steer, Force), S.ForceOffset);
}

void ModularVehicle::SimulateAerofoil(int32_t Index, const Controls& Inputs)
{
    Module& M = Modules[Index];
    const AerofoilSettings& S = SetupOf<AerofoilSettings>(M);

    switch (S.Type) {
    case EAerofoilType::Elevator: M.ControlSurfaceAngle = Inputs.Pitch * S.MaxControlAngle; break;
    case EAerofoilType::Rudder: M.ControlSurfaceAngle = Inputs.Yaw * S.MaxControlAngle; break;
    case EAerofoilType::Wing: M.ControlSurfaceAngle = Inputs.Roll * S.MaxControlAngle; break;
    case EAerofoilType::Fixed: break;
    }

    // lift and drag from the velocity in m/s
    const SimVec3 Velocity = M.LocalLinearVelocity * CmToMScaling();
    SimVec3 LocalForce = zero_vector();
    const float AirflowMagnitudeSqr = size_squared(Velocity);
    if (!(AirflowMagnitudeSqr < kSmallNumber)) {
        SimVec3 AirflowNormal = -Velocity;
        normalize(AirflowNormal);

        M.AngleOfAttack = RadToDeg(asin(dot(S.ForceAxis, AirflowNormal)));

        const float TotalControlAngle = M.ControlSurfaceAngle + S.Camber;
        const float Common = S.Area * (0.5f * RealWorldConsts::AirDensity() * AirflowMagnitudeSqr);

        // lift: a sine peaking at the stall angle, nothing past twice that
        const float TotalAngle = M.AngleOfAttack + TotalControlAngle;
        float LiftCoef = 0.f;
        if (!(abs(TotalAngle) > (S.StallAngle * 2.0f))) {
            LiftCoef = sin(TotalAngle * (kPi * 0.5f) / S.StallAngle) * 2.0f;
        }
        LiftCoef *= S.LiftMultiplier;

        float DragAngle = M.AngleOfAttack;
        if (DragAngle > 90.f) DragAngle = 180.f - DragAngle;
        if (DragAngle < -90.f) DragAngle = -180.f - DragAngle;
        const float Value = (DragAngle + TotalControlAngle) / (S.StallAngle + abs(TotalControlAngle));
        const float DragCoef = (0.05f + Value * Value) * S.DragMultiplier;

        LocalForce = S.ForceAxis * (Common * LiftCoef) + AirflowNormal * (Common * DragCoef);
    }

    // the centre of lift moves along a wing with the angle of attack
    float OffsetX = 0.0f;
    if (S.Type == EAerofoilType::Wing) {
        const float CentreOfLift =
            M.AngleOfAttack > S.StallAngle
                ? (M.AngleOfAttack - S.StallAngle) * 10.0f + 20.0f
                : (S.StallAngle - M.AngleOfAttack) * 20.0f / S.StallAngle + 20.0f;
        OffsetX = (CentreOfLift - 50.0f) / 100.0f;
    }
    const SimVec3 LocalOffset = (S.Offset + vec3(OffsetX, 0.0f, 0.0f)) * MToCmScaling();

    AddLocalForceAtPosition(Index, LocalForce * MToCmScaling(), LocalOffset);
}

} // namespace modular
} // namespace vehicle
} // namespace ages
