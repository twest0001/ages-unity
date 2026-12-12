// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosVehicleMovementComponent.cpp, Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Private/ChaosWheeledVehicleMovementComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// VehicleSim (src/vehicle_sim.hpp): the game-thread input handling in begin(),
// the physics-thread step in queries() and simulate(), and the dynamic state.

#include "src/vehicle_sim.hpp"

#include <new>

#include "epic/sim/wheeled_simulation.hpp"

namespace ages {
namespace vehicle {
namespace {

// Values of SimDynamic::transmission_override.
constexpr uint32_t kOverrideNone = 0;
constexpr uint32_t kOverrideManual = 1;
constexpr uint32_t kOverrideAutomatic = 2;

inline float Finite(float V) { return is_finite(V) ? V : 0.0f; }
inline bool IsFinite(const SimVec3& V) { return is_finite(V.x) && is_finite(V.y) && is_finite(V.z); }

} // namespace

struct VehicleSim::Impl {
    WheeledSimulation sim;

    float smoothed[INPUT_COUNT] = {};
    SleepState sleep;
    uint32_t transmission_override = kOverrideNone;
    uint32_t contact_mask = 0;
    uint32_t surface[AGES_VEHICLE_MAX_WHEELS] = {};

    // This step.
    float dt = 0.f;
    bool step_valid = false;
    bool woke = false;
    ControlInputs controls = {};
    SimStepEvents events = {};

    // Last outputs; kept while asleep.
    SimWheelOut out[AGES_VEHICLE_MAX_WHEELS] = {};
    SimTelemetry telemetry = {};

    uint32_t Count() const { return sim.setup.wheel_count; }
    int32_t CurrentGear() { return sim.vehicle.HasTransmission() ? sim.vehicle.GetTransmission().GetCurrentGear() : 0; }
    int32_t TargetGear() { return sim.vehicle.HasTransmission() ? sim.vehicle.GetTransmission().GetTargetGear() : 0; }

    void Reset()
    {
        SetupVehicle(sim.setup, sim.vehicle);
        sim.state = VehicleState();
        for (uint32_t i = 0; i < AGES_VEHICLE_MAX_WHEELS; ++i) {
            sim.wheels[i] = WheelState();
            sim.external_drive_torque[i] = 0.f;
            sim.external_brake_torque[i] = 0.f;
            surface[i] = 0;
            out[i] = SimWheelOut{};
            out[i].local = pose_identity();
        }
        for (int32_t i = 0; i < INPUT_COUNT; ++i) smoothed[i] = 0.f;
        sleep = SleepState();
        transmission_override = kOverrideNone;
        contact_mask = 0;
        step_valid = false;
        woke = false;
        controls = ControlInputs{};
        events = SimStepEvents{};
        telemetry = SimTelemetry{};
        if (sim.vehicle.HasEngine()) {
            EngineSim& Engine = sim.vehicle.GetEngine();
            Engine.RestoreEngineOmega(RPMToOmega(Engine.Setup().EngineIdleRPM));
        }
        UpdateTelemetry();
    }

    void UpdateTelemetry()
    {
        SimTelemetry& T = telemetry;
        T.gear = CurrentGear();
        T.target_gear = TargetGear();
        if (sim.vehicle.HasEngine()) {
            EngineSim& Engine = sim.vehicle.GetEngine();
            T.engine_rpm = Engine.GetEngineRPM();
            T.engine_torque = Engine.GetEngineTorque();
            if (sim.vehicle.HasTransmission()) {
                T.transmission_torque =
                    sim.vehicle.GetTransmission().GetTransmissionTorque(Engine.GetTorqueFromRPM(false));
            }
        }
        T.forward_speed = sim.state.forward_speed;
        T.forward_acceleration = sim.state.forwards_acceleration;
        T.local_velocity = sim.state.local_velocity;
        T.local_g_force = sim.state.local_g_force;
        T.steering = smoothed[INPUT_STEERING];
        T.throttle = smoothed[INPUT_THROTTLE];
        T.brake = smoothed[INPUT_BRAKE];
        T.handbrake = smoothed[INPUT_HANDBRAKE];
        T.pitch = smoothed[INPUT_PITCH];
        T.roll = smoothed[INPUT_ROLL];
        T.yaw = smoothed[INPUT_YAW];
        T.flags = 0;
        if (sim.state.bVehicleInAir) T.flags |= AGES_VEHICLE_TELEMETRY_IN_AIR;
        if (sim.state.bAllWheelsOnGround) T.flags |= AGES_VEHICLE_TELEMETRY_ALL_GROUNDED;
        if (sleep.bSleeping) T.flags |= AGES_VEHICLE_TELEMETRY_ASLEEP;
        if (T.gear != T.target_gear) T.flags |= AGES_VEHICLE_TELEMETRY_GEAR_CHANGING;
        if (sim.vehicle.HasEngine()) T.flags |= AGES_VEHICLE_TELEMETRY_MECHANICAL;
    }
};

VehicleSim::VehicleSim() : impl_(nullptr) {}

VehicleSim::~VehicleSim()
{
    if (impl_) {
        impl_->~Impl();
        sim_free(impl_);
    }
}

ages_result VehicleSim::configure(const ages_vehicle_desc& desc, bool keep_dynamic)
{
    const ages_result Valid = ValidateDesc(desc);
    if (Valid != AGES_OK) return Valid; // the old setup stays

    SimDynamic Saved = {};
    const bool bKeep = keep_dynamic && impl_ && impl_->Count() == desc.wheel_count;
    if (bKeep) save(&Saved);

    if (!impl_) {
        void* Memory = sim_alloc(sizeof(Impl), alignof(Impl));
        if (!Memory) return AGES_ERR_OUT_OF_MEMORY;
        impl_ = ::new (Memory) Impl();
    }

    WheeledSimulation& S = impl_->sim;
    S.setup.~VehicleSetup();
    ::new (static_cast<void*>(&S.setup)) VehicleSetup();
    FillVehicleSetup(desc, S.setup);
    for (uint32_t i = 0; i < AGES_VEHICLE_MAX_WHEELS; ++i) {
        S.sweep_shape[i] = i < desc.wheel_count ? static_cast<uint8_t>(desc.wheels[i].sweep_shape) : 0;
    }
    impl_->Reset();

    if (bKeep) {
        // The new gearbox and smoothing may be smaller than the old ones.
        const int32_t Lowest = -S.setup.transmission.ReverseRatios.Num();
        const int32_t Highest = S.setup.transmission.ForwardRatios.Num();
        const bool bMechanical = S.vehicle.HasTransmission();
        Saved.current_gear = bMechanical ? clamp(Saved.current_gear, Lowest, Highest) : 0;
        Saved.target_gear = bMechanical ? clamp(Saved.target_gear, Lowest, Highest) : 0;
        for (uint32_t i = 0; i < Saved.wheel_count; ++i) {
            SimWheelDynamic& W = Saved.wheels[i];
            const uint32_t Smoothing = static_cast<uint32_t>(S.setup.suspension[i].SuspensionSmoothing);
            if (W.averaging_num > Smoothing) W.averaging_num = Smoothing;
            if (W.averaging_count >= (Smoothing ? Smoothing : 1u)) W.averaging_count = 0;
        }
        const ages_result Loaded = load(Saved);
        if (Loaded != AGES_OK) impl_->Reset(); // non-finite old state: start fresh
    }
    return AGES_OK;
}

uint32_t VehicleSim::wheel_count() const { return impl_ ? impl_->Count() : 0u; }

void VehicleSim::begin(float dt, const SimVec3& gravity, const SimBody& body, const SimInput& input)
{
    if (!impl_) return;
    Impl& I = *impl_;
    WheeledSimulation& S = I.sim;

    I.dt = dt;
    I.woke = false;
    const int32_t GearBefore = I.CurrentGear();
    I.events = SimStepEvents{};
    I.events.from_gear = GearBefore;
    I.events.to_gear = GearBefore;
    I.step_valid = is_finite(dt) && dt > 0.f && is_finite(body.mass) && body.mass > 0.f && IsFinite(gravity)
        && IsFinite(body.pose.pos) && IsFinite(body.linear_velocity) && IsFinite(body.angular_velocity)
        && IsFinite(body.center_of_mass);
    if (!I.step_valid) return;

    // sanitise the inputs
    const float RawSteering = clamp(Finite(input.steering), -1.f, 1.f);
    const float RawThrottle = clamp(Finite(input.throttle), 0.f, 1.f);
    const float RawBrake = clamp(Finite(input.brake), 0.f, 1.f);
    const float RawHandbrake = clamp(Finite(input.handbrake), 0.f, 1.f);
    const float RawPitch = clamp(Finite(input.pitch), -1.f, 1.f);
    const float RawRoll = clamp(Finite(input.roll), -1.f, 1.f);
    const float RawYaw = clamp(Finite(input.yaw), -1.f, 1.f);

    S.CaptureState(body, gravity.z, dt);

    I.transmission_override = (input.flags & AGES_VEHICLE_INPUT_MANUAL_GEARS) ? kOverrideManual
        : (input.flags & AGES_VEHICLE_INPUT_AUTOMATIC_GEARS)                  ? kOverrideAutomatic
                                                                              : kOverrideNone;
    const int32_t TransmissionType = I.transmission_override == kOverrideManual ? AGES_VEHICLE_TRANSMISSION_MANUAL
        : I.transmission_override == kOverrideAutomatic                         ? AGES_VEHICLE_TRANSMISSION_AUTOMATIC
                                                        : static_cast<int32_t>(S.setup.transmission_type);

    // Gear requests, then the automatic reverse/first selection.
    if (S.vehicle.HasTransmission()) {
        TransmissionSim& Transmission = S.vehicle.GetTransmission();
        Transmission.AccessSetup().TransmissionType = static_cast<ETransmissionType>(TransmissionType);
        if ((input.flags & AGES_VEHICLE_INPUT_SET_GEAR) && input.target_gear != Transmission.GetTargetGear()) {
            Transmission.SetGear(input.target_gear, (input.flags & AGES_VEHICLE_INPUT_SET_GEAR_IMMEDIATE) != 0);
        }
        int32_t Gear = 0;
        if (SelectGear(S.setup.input, RawThrottle, RawBrake, S.state.forward_speed, Transmission.GetCurrentGear(),
                       Transmission.GetTargetGear(), TransmissionType == AGES_VEHICLE_TRANSMISSION_AUTOMATIC, &Gear)
            && Gear != Transmission.GetTargetGear()) {
            Transmission.SetGear(Gear, true);
        }
    }

    float ModifiedThrottle = 0.f;
    float ModifiedBrake = 0.f;
    CalcThrottleBrakeInput(S.setup.input, RawThrottle, RawBrake, S.state.forward_speed, I.TargetGear(),
                           ModifiedThrottle, ModifiedBrake);

    // Input smoothing.
    const float Targets[INPUT_COUNT] = {RawSteering, ModifiedThrottle, ModifiedBrake, RawHandbrake,
                                        RawPitch, RawRoll, RawYaw};
    for (int32_t i = 0; i < INPUT_COUNT; ++i) {
        I.smoothed[i] = S.setup.input.Rate[i].InterpInputValue(dt, I.smoothed[i], Targets[i]);
    }

    // Sleep looks at the smoothed values and the last step's contacts.
    const uint32_t Count = I.Count();
    uint32_t Grounded = 0;
    for (uint32_t i = 0; i < Count; ++i) Grounded += (I.contact_mask >> i) & 1u;

    ControlInputs Smoothed = {};
    Smoothed.SteeringInput = I.smoothed[INPUT_STEERING];
    Smoothed.ThrottleInput = I.smoothed[INPUT_THROTTLE];
    Smoothed.BrakeInput = I.smoothed[INPUT_BRAKE];
    Smoothed.HandbrakeInput = I.smoothed[INPUT_HANDBRAKE];
    Smoothed.PitchInput = I.smoothed[INPUT_PITCH];
    Smoothed.RollInput = I.smoothed[INPUT_ROLL];
    Smoothed.YawInput = I.smoothed[INPUT_YAW];

    SleepInputs Sleep = {};
    Sleep.Inputs = &Smoothed;
    Sleep.bHostBodyAsleep = (body.flags & AGES_VEHICLE_BODY_SLEEPING) != 0;
    Sleep.bAllWheelsOnGround = Grounded == Count;
    Sleep.UpAxisZ = S.state.up.z;
    Sleep.SpeedSqr = size_squared(S.state.velocity);
    Sleep.SleepThreshold = S.setup.SleepThreshold;
    Sleep.SleepSlopeLimit = S.setup.SleepSlopeLimit;
    Sleep.bSleepDisabled = S.setup.bSleepDisabled;

    const bool bWasSleeping = I.sleep.bSleeping;
    ProcessSleeping(I.sleep, Sleep);
    I.woke = bWasSleeping && !I.sleep.bSleeping;
    I.events.woke = I.woke ? 1u : 0u;
    I.events.slept = (!bWasSleeping && I.sleep.bSleeping) ? 1u : 0u;

    // What the physics step reads: the response curves apply here.
    ControlInputs& C = I.controls;
    C = Smoothed;
    C.SteeringInput = S.setup.input.Rate[INPUT_STEERING].CalcControlFunction(Smoothed.SteeringInput);
    C.ThrottleInput = S.setup.input.Rate[INPUT_THROTTLE].CalcControlFunction(Smoothed.ThrottleInput);
    C.BrakeInput = S.setup.input.Rate[INPUT_BRAKE].CalcControlFunction(Smoothed.BrakeInput);
    C.PitchInput = S.setup.input.Rate[INPUT_PITCH].CalcControlFunction(Smoothed.PitchInput);
    C.RollInput = S.setup.input.Rate[INPUT_ROLL].CalcControlFunction(Smoothed.RollInput);
    C.YawInput = S.setup.input.Rate[INPUT_YAW].CalcControlFunction(Smoothed.YawInput);
    C.GearUpInput = (input.flags & AGES_VEHICLE_INPUT_GEAR_UP) != 0;
    C.GearDownInput = (input.flags & AGES_VEHICLE_INPUT_GEAR_DOWN) != 0;
    C.TransmissionType = TransmissionType;
    C.ParkingEnabled = (input.flags & AGES_VEHICLE_INPUT_PARKING) != 0 || S.setup.input.bParkEnabled;

    if (!I.sleep.bSleeping) {
        S.CaptureWheelStates();
        S.SetupSuspension(gravity.z);
    }
}

void VehicleSim::queries(SimQuery* out) const
{
    if (!impl_ || !out) return;
    const Impl& I = *impl_;
    const bool bTrace = I.step_valid && !I.sleep.bSleeping && I.sim.setup.bSuspensionEnabled;
    for (uint32_t i = 0; i < I.Count(); ++i) {
        if (bTrace) {
            out[i] = I.sim.Query(i);
        } else {
            out[i] = SimQuery{};
            out[i].direction = vec3(0.f, 0.f, -1.f);
        }
    }
}

void VehicleSim::simulate(const SimHit* hits, SimForces* out_forces, SimWheelOut* out_wheels)
{
    if (out_forces) *out_forces = SimForces{};
    if (!impl_) return;
    Impl& I = *impl_;
    WheeledSimulation& S = I.sim;
    const uint32_t Count = I.Count();

    if (I.step_valid) {
        if (I.sleep.bSleeping) {
            if (out_forces) out_forces->flags = AGES_VEHICLE_FORCE_ASLEEP;
        } else {
            S.forces.Begin(S.state.com, S.state.mass, I.dt);
            S.TakeHits(hits);
            S.ApplyInput(I.controls);
            S.UpdateSimulation(I.dt, I.controls);
            S.FillOutputState(I.out);

            uint32_t Mask = 0;
            for (uint32_t i = 0; i < Count; ++i) {
                if (S.vehicle.Wheels[static_cast<int32_t>(i)].InContact()) {
                    Mask |= 1u << i;
                    I.surface[i] = S.wheels[i].hit.surface;
                }
            }
            I.events.contact_begin_mask = Mask & ~I.contact_mask;
            I.events.contact_end_mask = I.contact_mask & ~Mask;
            I.contact_mask = Mask;

            if (out_forces) {
                *out_forces = S.forces.Net();
                if (I.woke) out_forces->flags |= AGES_VEHICLE_FORCE_WAKE;
            }
        }
        I.events.to_gear = I.CurrentGear();
        I.UpdateTelemetry();
    }
    wheels(out_wheels);
}

SimStepEvents VehicleSim::events() const { return impl_ ? impl_->events : SimStepEvents{}; }

void VehicleSim::telemetry(SimTelemetry* out) const
{
    if (!out) return;
    *out = impl_ ? impl_->telemetry : SimTelemetry{};
}

void VehicleSim::wheels(SimWheelOut* out) const
{
    if (!impl_ || !out) return;
    for (uint32_t i = 0; i < impl_->Count(); ++i) out[i] = impl_->out[i];
}

void VehicleSim::reset()
{
    if (impl_) impl_->Reset();
}

void VehicleSim::set_external_torques(const float* drive_nm, const float* brake_nm)
{
    if (!impl_) return;
    for (uint32_t i = 0; i < impl_->Count(); ++i) {
        impl_->sim.external_drive_torque[i] = drive_nm ? Finite(drive_nm[i]) : 0.f;
        impl_->sim.external_brake_torque[i] = brake_nm ? Finite(brake_nm[i]) : 0.f;
    }
}

void VehicleSim::save(SimDynamic* out) const
{
    if (!out) return;
    *out = SimDynamic{};
    if (!impl_) return;
    Impl& I = *impl_;
    WheeledSimulation& S = I.sim;

    if (S.vehicle.HasEngine()) out->engine_omega = S.vehicle.GetEngine().GetEngineOmega();
    out->current_gear = I.CurrentGear();
    out->target_gear = I.TargetGear();
    if (S.vehicle.HasTransmission()) {
        out->gear_change_time_left = S.vehicle.GetTransmission().GetCurrentGearChangeTime();
    }
    static_assert(INPUT_COUNT == 7, "SimDynamic::smoothed");
    for (int32_t i = 0; i < INPUT_COUNT; ++i) out->smoothed[i] = I.smoothed[i];
    out->previous_raw_steering = I.sleep.PrevSteeringInput;
    out->last_local_velocity = S.state.last_local_velocity;
    out->sleep_counter = static_cast<uint32_t>(I.sleep.SleepCounter);
    out->asleep = I.sleep.bSleeping ? 1u : 0u;
    out->transmission_override = I.transmission_override;
    out->wheel_count = I.Count();

    for (uint32_t i = 0; i < I.Count(); ++i) {
        const WheelSim& Wheel = S.vehicle.Wheels[static_cast<int32_t>(i)];
        const SuspensionSim& Suspension = S.vehicle.Suspension[static_cast<int32_t>(i)];
        SimWheelDynamic& W = out->wheels[i];
        W.omega = Wheel.GetAngularVelocity();
        W.angular_position = Wheel.GetAngularPosition();
        W.last_displacement = Suspension.GetLastDisplacement();
        // AGES: the sim never reads the suspension's last spring length, so the
        // field carries last step's longitudinal ground speed (cm/s), which
        // the wheel-spin test reads before friction updates it.
        W.last_spring_length = Wheel.GetRoadSpeed();
        for (int32_t k = 0; k < kNumSusAveraging; ++k) W.averaged_length[k] = Suspension.GetAveragingLength(k);
        W.averaging_count = static_cast<uint32_t>(Suspension.GetAveragingCount());
        W.averaging_num = static_cast<uint32_t>(Suspension.GetAveragingNum());
        W.external_drive_torque = S.external_drive_torque[i];
        W.external_brake_torque = S.external_brake_torque[i];
        W.in_contact = (I.contact_mask >> i) & 1u;
        W.surface = I.surface[i];
    }
}

ages_result VehicleSim::load(const SimDynamic& in)
{
    if (!impl_) return AGES_ERR_INVALID_ARG;
    Impl& I = *impl_;
    WheeledSimulation& S = I.sim;

    // Validate everything before touching anything.
    if (in.wheel_count != I.Count()) return AGES_ERR_INVALID_ARG;
    const bool bMechanical = S.vehicle.HasTransmission();
    const int32_t Lowest = bMechanical ? -S.setup.transmission.ReverseRatios.Num() : 0;
    const int32_t Highest = bMechanical ? S.setup.transmission.ForwardRatios.Num() : 0;
    if (in.current_gear < Lowest || in.current_gear > Highest || in.target_gear < Lowest || in.target_gear > Highest) {
        return AGES_ERR_INVALID_ARG;
    }
    if (!is_finite(in.engine_omega) || !is_finite(in.gear_change_time_left) || !is_finite(in.previous_raw_steering)
        || !IsFinite(in.last_local_velocity) || in.asleep > 1u || in.transmission_override > kOverrideAutomatic
        || in.sleep_counter > 0x7fffffffu) {
        return AGES_ERR_INVALID_ARG;
    }
    for (int32_t i = 0; i < INPUT_COUNT; ++i) {
        if (!is_finite(in.smoothed[i])) return AGES_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0; i < in.wheel_count; ++i) {
        const SimWheelDynamic& W = in.wheels[i];
        const uint32_t Smoothing = static_cast<uint32_t>(S.setup.suspension[i].SuspensionSmoothing);
        if (!is_finite(W.omega) || !is_finite(W.angular_position) || !is_finite(W.last_displacement)
            || !is_finite(W.last_spring_length) || !is_finite(W.external_drive_torque)
            || !is_finite(W.external_brake_torque) || W.in_contact > 1u || W.averaging_num > Smoothing
            || W.averaging_count >= (Smoothing ? Smoothing : 1u)) {
            return AGES_ERR_INVALID_ARG;
        }
        for (int32_t k = 0; k < kNumSusAveraging; ++k) {
            if (!is_finite(W.averaged_length[k])) return AGES_ERR_INVALID_ARG;
        }
    }

    if (S.vehicle.HasEngine()) S.vehicle.GetEngine().RestoreEngineOmega(in.engine_omega);
    if (bMechanical) {
        TransmissionSim& Transmission = S.vehicle.GetTransmission();
        Transmission.SetCurrentGear(in.current_gear);
        Transmission.SetTargetGear(in.target_gear);
        Transmission.SetCurrentGearChangeTime(in.gear_change_time_left);
    }
    for (int32_t i = 0; i < INPUT_COUNT; ++i) I.smoothed[i] = in.smoothed[i];
    I.sleep.PrevSteeringInput = in.previous_raw_steering;
    I.sleep.SleepCounter = static_cast<int32_t>(in.sleep_counter);
    I.sleep.bSleeping = in.asleep != 0;
    I.transmission_override = in.transmission_override;
    S.state.last_local_velocity = in.last_local_velocity;
    I.contact_mask = 0;

    for (uint32_t i = 0; i < in.wheel_count; ++i) {
        WheelSim& Wheel = S.vehicle.Wheels[static_cast<int32_t>(i)];
        SuspensionSim& Suspension = S.vehicle.Suspension[static_cast<int32_t>(i)];
        const SimWheelDynamic& W = in.wheels[i];
        Wheel.SetAngularVelocity(W.omega);
        Wheel.SetAngularPosition(W.angular_position);
        Wheel.SetVehicleGroundSpeed(vec3(W.last_spring_length, 0.f, 0.f));
        Wheel.SetOnGround(W.in_contact != 0);
        Suspension.SetLastDisplacement(W.last_displacement);
        for (int32_t k = 0; k < kNumSusAveraging; ++k) Suspension.SetAveragingLength(k, W.averaged_length[k]);
        Suspension.SetAveragingCount(static_cast<int32_t>(W.averaging_count));
        Suspension.SetAveragingNum(static_cast<int32_t>(W.averaging_num));
        S.external_drive_torque[i] = W.external_drive_torque;
        S.external_brake_torque[i] = W.external_brake_torque;
        I.contact_mask |= W.in_contact << i;
        I.surface[i] = W.surface;
    }
    I.UpdateTelemetry();
    return AGES_OK;
}

} // namespace vehicle
} // namespace ages
