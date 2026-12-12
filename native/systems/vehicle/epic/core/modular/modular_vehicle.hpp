// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/{Public,Private}/SimModule/
//   {SimModuleTree,SimulationModuleBase,TorqueSimModule,EngineModule,ClutchModule,TransmissionModule,AxleModule,
//   WheelModule,ChassisModule,MotorModule,ThrusterModule,AerofoilModule,SuspensionBaseInterface}.{h,cpp}
//   and Engine/Plugins/Experimental/ChaosModularVehicle/Source/ChaosModularVehicleEngine/{Public,Private}/ChaosModularVehicle/SuspensionSimModule.{h,cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A vehicle built from modules joined in a tree. Torque goes from a module to
// its children (engine -> clutch -> transmission -> axle -> wheel) and braking
// torque and speed come back. The modules live in one flat array and each names
// its parent, which is always added first.
//
// Everything is in the sim frame: X forward, Y right, Z up, centimetres.
// Setups are held by pointer: they outlive the vehicle and are not owned by it.
// The state is plain data, so a copy of ModularVehicle is a snapshot.
#ifndef AGES_VEHICLE_CORE_MODULAR_VEHICLE_HPP
#define AGES_VEHICLE_CORE_MODULAR_VEHICLE_HPP

#include "epic/core/aerofoil.hpp"
#include "epic/core/vehicle_utility.hpp"

namespace ages {
namespace vehicle {
namespace modular {

constexpr int32_t kMaxModules = 64;
constexpr int32_t kMaxForces = 2 * kMaxModules; // a module adds at most two a step
constexpr int32_t kNoModule = -1;

enum class EModule : int32_t {
    Chassis = 0,
    Engine,
    Clutch,
    Transmission,
    Axle,
    Wheel,
    Suspension,
    Motor,
    Thruster,
    Aerofoil,
};

enum class ETreeOrder : int32_t { LeafFirst = 0, RootFirst, LeafFirstBFS };

// The driver's controls. Clutch 0 is engaged, 1 is open.
struct Controls {
    float Throttle = 0.f;
    float Brake = 0.f;
    float Steering = 0.f;
    float Handbrake = 0.f;
    float Clutch = 0.f;
    float Boost = 0.f;
    float Reverse = 0.f;
    float ChangeUp = 0.f;
    float ChangeDown = 0.f;
    float Pitch = 0.f;
    float Roll = 0.f;
    float Yaw = 0.f;
};

/* ---- setups (defaults as in 5.9) ------------------------------------------ */
struct EngineSettings {
    NormalisedGraph TorqueCurve;
    float MaxTorque = 300.f;         // [N.m]
    float MaxRPM = 6000.f;
    float IdleRPM = 1200.f;
    float EngineBrakeEffect = 50.f;  // [N.m]
    float EngineInertia = 100.f;

    EngineSettings()
    {
        const float Defaults[] = {0.5f, 0.5f, 0.5f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f, 0.9f, 0.7f, 0.5f};
        for (float Value : Defaults) TorqueCurve.AddNormalized(Value);
    }
};

struct ClutchSettings {
    float ClutchStrength = 1.f;
};

struct TransmissionSettings {
    float ForwardRatios[AGES_VEHICLE_MAX_FORWARD_GEARS] = {2.85f, 2.02f, 1.35f, 1.0f};
    float ReverseRatios[AGES_VEHICLE_MAX_REVERSE_GEARS] = {2.86f};
    int32_t NumForwardRatios = 4;
    int32_t NumReverseRatios = 1;
    float FinalDriveRatio = 3.f;
    float ChangeUpRPM = 5000.f;
    float ChangeDownRPM = 2500.f;
    float GearChangeTime = 0.5f;     // [s]
    float GearHysteresisTime = 2.0f; // [s]
    float TransmissionEfficiency = 1.f; // AGES: kept as in 5.9: the module never reads it
    bool Automatic = true;
    bool AutoReverse = true;
};

struct AxleSettings {
    float AxleInertia = 1.f;
};

struct WheelSettings {
    float Radius = 30.f; // [cm]
    float Width = 20.f;
    float WheelInertia = 100.f;
    float FrictionMultiplier = 3.0f;
    float LateralSlipGraphMultiplier = 1.0f;
    float CorneringStiffness = 1000.0f;
    Graph LateralSlipGraph;
    float SlipAngleLimit = 8.0f; // AGES: kept as in 5.9: clamps a value the force does not use
    float SlipModifier = 0.9f;
    bool ABSEnabled = true;
    bool TractionControlEnabled = true;
    bool SteeringEnabled = false;
    bool HandbrakeEnabled = false;
    bool AutoHandbrakeEnabled = false;
    float AutoHandbrakeVelocityThreshold = 10.0f;
    float MaxSteeringAngle = 45.f; // [degrees]
    float MaxBrakeTorque = 4000.f;
    float HandbrakeTorque = 3000.f;
    float MaxRotationVel = 100.0f; // [rad/s]
    bool AxisY = false;            // the wheel rolls along Y instead of X
    bool ReverseDirection = false;
    SimVec3 ForceOffset = {0.f, 0.f, 0.f};
};

struct SuspensionSettings {
    SimVec3 SuspensionAxis = {0.f, 0.f, -1.f};
    float MaxRaise = 5.f;  // [cm]
    float MaxDrop = 5.f;   // [cm]
    float MaxLength = 0.f; // [cm]
    float SpringRate = 1.f;
    float SpringDamping = 0.9f;
    float SuspensionForceEffect = 100.0f; // load on the wheel per unit of spring force
};

struct ChassisSettings {
    float AreaMetresSquared = 2.0f;
    float DragCoefficient = 0.5f;
    float DensityOfMedium = RealWorldConsts::AirDensity();
    float XAxisMultiplier = 1.0f;
    float YAxisMultiplier = 1.0f;
    float AngularDamping = 100000.0f;
};

struct MotorSettings {
    float MaxRPM = 1.0f;
    float MaxTorque = 100.0f;
    float EngineInertia = 1.0f;
};

struct ThrusterSettings {
    float MaxThrustForce = 0.f;
    SimVec3 ForceAxis = {1.f, 0.f, 0.f};
    SimVec3 SteeringAxis = {0.f, 0.f, 1.f};
    SimVec3 ForceOffset = {0.f, 0.f, 0.f};
    float MaxSteeringAngle = 0.f;
    float SteeringForceEffect = 1.0f;
    float BoostMultiplier = 2.0f;
    bool SteeringEnabled = false;
};

struct AerofoilSettings {
    SimVec3 Offset = {0.f, 0.f, 0.f}; // [m], unlike AerofoilConfig
    SimVec3 ForceAxis = {0.f, 0.f, 1.f};
    float Area = 5.0f; // [m^2]
    float Camber = 3.0f;
    float MaxControlAngle = 1.f;
    float StallAngle = 16.0f;
    EAerofoilType Type = EAerofoilType::Fixed;
    float LiftMultiplier = 1.0f;
    float DragMultiplier = 1.0f;
};

/* ---- one module ------------------------------------------------------------ */
// Setup and state. Fields below the torque block are used by one kind only.
struct Module {
    EModule Type = EModule::Chassis;
    int32_t Parent = kNoModule;
    const void* Setup = nullptr; // the Settings struct matching Type
    bool Enabled = true;
    SimPose Local = {{0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f}}; // in the vehicle frame
    // in the module frame, from SetBodyState
    SimVec3 LocalLinearVelocity = {0.f, 0.f, 0.f};
    SimVec3 LocalAngularVelocity = {0.f, 0.f, 0.f};

    // torque modules
    float DriveTorque = 0.f;
    float LoadTorque = 0.f;
    float BrakingTorque = 0.f;
    float AngularVelocity = 0.f; // [rad/s]
    float AngularPosition = 0.f; // (-2pi, 2pi)

    // wheel
    float SurfaceFriction = 1.f;
    float ForceIntoSurface = 0.f;
    float MassPerWheel = 500.f;
    float SteerAngleDegrees = 0.f; // also the thruster's
    float SlipAngle = 0.f;
    float BrakeTorque = 0.f;
    bool TouchingGround = false;
    SimVec3 GroundVelocity = {0.f, 0.f, 0.f};     // of the surface, vehicle frame
    SimVec3 ForceFromFriction = {0.f, 0.f, 0.f};
    SimVec3 GroundReaction = {0.f, 0.f, 0.f};     // on a moving ground body, vehicle frame

    // suspension
    int32_t LinkedWheel = kNoModule;
    float SpringDisplacement = 0.f;
    float LastDisplacement = 0.f;
    float SpringSpeed = 0.f;

    // transmission
    int32_t CurrentGear = 1;
    int32_t TargetGear = 1;
    float CurrentGearChangeTime = 0.f;
    float GearHysteresisTimer = 0.f;
    bool AllowedToChangeGear = true;

    // clutch, aerofoil
    float ClutchValue = 0.f;
    float ControlSurfaceAngle = 0.f;
    float AngleOfAttack = 0.f;

    bool IsTorqueModule() const
    {
        return Type == EModule::Engine || Type == EModule::Clutch || Type == EModule::Transmission
               || Type == EModule::Axle || Type == EModule::Wheel || Type == EModule::Motor;
    }
    float GetRPM() const { return OmegaToRPM(AngularVelocity); }
    void SetRPM(float InRPM) { AngularVelocity = RPMToOmega(InRPM); }
};

// A force or torque for the body, in the vehicle frame. Forces act at Position
// (relative to the vehicle origin).
struct ModuleForce {
    int32_t ModuleIndex = kNoModule;
    bool IsTorque = false;
    SimVec3 Force = {0.f, 0.f, 0.f};
    SimVec3 Position = {0.f, 0.f, 0.f};
};

/* ---- the vehicle ----------------------------------------------------------- */
class ModularVehicle {
public:
    void Reset();

    // Each returns the new module's index, or kNoModule when the array is full
    // or Parent is neither kNoModule nor an earlier module.
    int32_t Add(const ChassisSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const EngineSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const ClutchSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const TransmissionSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const AxleSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const WheelSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const SuspensionSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const MotorSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const ThrusterSettings* Setup, int32_t Parent, const SimPose& Local);
    int32_t Add(const AerofoilSettings* Setup, int32_t Parent, const SimPose& Local);

    // The suspension loads this wheel. False unless the indices are one of each.
    bool LinkSuspension(int32_t Suspension, int32_t Wheel);

    int32_t Num() const { return Count; }
    Module& Get(int32_t Index) { return Modules[Index]; }
    const Module& Get(int32_t Index) const { return Modules[Index]; }

    // Velocities of the body in the vehicle frame: linear at the centre of mass
    // (cm/s) and angular (rad/s). Sets every module's local velocities.
    void SetBodyState(const SimVec3& LinearVelocity, const SimVec3& AngularVelocity, const SimVec3& CenterOfMass);

    // The traced distance from the suspension's raised end less the wheel radius.
    void SetSpringLength(int32_t Suspension, float InLength);
    float GetSpringLength(int32_t Suspension) const;
    // How far to move the visual wheel from its mounted place, vehicle frame.
    SimVec3 GetSuspensionMovement(int32_t Suspension) const;
    void GetTraceEndpoints(int32_t Suspension, const SimPose& BodyTransform, const SimVec3& Velocity,
                           float WheelRadius, float DeltaTime, float TimeDilation, SimVec3& OutStart,
                           SimVec3& OutEnd) const;

    float GetGearRatio(int32_t Transmission, int32_t Gear) const;
    void SetGear(int32_t Transmission, int32_t Gear, bool Immediate = false);

    // One step. Replaces the force list.
    void Simulate(float DeltaTime, const Controls& Inputs, ETreeOrder Order = ETreeOrder::LeafFirst);

    int32_t NumForces() const { return ForceCount; }
    const ModuleForce& GetForce(int32_t Index) const { return Forces[Index]; }

private:
    int32_t AddModule(EModule Type, const void* Setup, int32_t Parent, const SimPose& Local);
    bool Is(int32_t Index, EModule Type) const { return Index >= 0 && Index < Count && Modules[Index].Type == Type; }

    void SimulateSubtree(int32_t Index, float DeltaTime, const Controls& Inputs, ETreeOrder Order);
    void SimulateModule(int32_t Index, float DeltaTime, const Controls& Inputs);
    void SimulateEngine(int32_t Index, float DeltaTime, const Controls& Inputs);
    void SimulateClutch(int32_t Index, const Controls& Inputs);
    void SimulateTransmission(int32_t Index, float DeltaTime, const Controls& Inputs);
    void SimulateAxle(int32_t Index, float DeltaTime);
    void SimulateWheel(int32_t Index, float DeltaTime, const Controls& Inputs);
    void SimulateSuspension(int32_t Index, float DeltaTime);
    void SimulateChassis(int32_t Index);
    void SimulateMotor(int32_t Index, float DeltaTime, const Controls& Inputs);
    void SimulateThruster(int32_t Index, const Controls& Inputs);
    void SimulateAerofoil(int32_t Index, const Controls& Inputs);

    void TransmitTorque(int32_t Index, float PushedTorque, float BrakeTorque = 0.f, float GearingRatio = 1.0f,
                        float ClutchSlip = 1.0f);
    void IntegrateAngularVelocity(Module& M, float DeltaTime, float Inertia, float MaxRotationVel = kMaxFloat);

    // Force and Position are in the module's frame; Position is an offset from
    // the module's origin along the vehicle axes.
    void AddLocalForceAtPosition(int32_t Index, const SimVec3& Force, const SimVec3& Position);
    void AddLocalTorque(int32_t Index, const SimVec3& Torque);

    Module Modules[kMaxModules];
    ModuleForce Forces[kMaxForces];
    int32_t Count = 0;
    int32_t ForceCount = 0;
};

} // namespace modular
} // namespace vehicle
} // namespace ages

#endif // AGES_VEHICLE_CORE_MODULAR_VEHICLE_HPP
