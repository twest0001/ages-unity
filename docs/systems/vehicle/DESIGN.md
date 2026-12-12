# Vehicles: design (ages_vehicle)

Awesome Game Engine Systems (AGES). The contracts are committed and compile-checked:

| File | What it is |
|---|---|
| `native/systems/vehicle/include/ages/ages_vehicle.h` | Worlds, vehicle setups, the four-call step, wheel traces, forces out, wheel states, telemetry, events |
| `native/systems/vehicle/src/vehicle_sim.hpp` | The sim frame types, the `VehicleSim` facade, the dynamic state, the allocator hooks |
| `Packages/com.twest.ages.vehicles/Runtime/Generated/AgesVehicle.g.cs` | C# binding (`Ages.Vehicles`), from `scripts/gen_bindings.py` |

Check: `distrobox enter ages-build -- bash native/tests/headers/check_vehicle_headers.sh` (gcc, clang, MinGW; C11 and C++17; `-Wpadded -Werror`; the internal header as C++17) prints `AGES-PASS vehicle headers`. `python3 scripts/gen_bindings.py --check` is clean (7 headers, 74 structs), and its layout dump compiles and runs with every vehicle struct at the size the header asserts.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched into a local copy of the source (§12). There is **no derived ABI header**: every struct in the ABI is our own design. The ported code sits behind it in `native/systems/vehicle/epic/` (§3).

---

## 0. Decisions at a glance

1. **One library, `ages_vehicle`** (system `vehicle`, package `com.twest.ages.vehicles`, namespace `Ages.Vehicles`). It ports the classic wheeled vehicle: tyres, suspension, engine, transmission, differential, steering, aerodynamics, aerofoils, thrusters, arcade assists, input smoothing, sleeping. The modular drivetrain is a later milestone (M5), added as new functions in a minor version.
2. **The library owns no rigid body.** Each step the host gives the chassis state (pose, velocities, centre of mass, mass) and gets back a net world force and torque about the centre of mass, plus an angular acceleration applied ignoring inertia (the source's "acceleration change" torques). The same library drives a Unity `Rigidbody` (PhysX) now, a `phys` body later (M4), and a test integrator in `ages_host_cli`. "Second physics world next to PhysX" (the phys decision) does not apply to vehicles until M4: in Unity the vehicle drives an ordinary `Rigidbody`.
3. **Host-run wheel traces.** The step is `step_begin` (MAIN) → `wheel_queries_range` (RANGE) → host batch traces → `simulate_range` (RANGE) → `step_end` (MAIN). No callbacks, no host `parallel_for`. Vehicles are independent, so RANGE over vehicles is the natural split. **No ABI diff is needed** (the core-extensions `parallel_for` is not used).
4. **The ported code runs unchanged in a "sim frame".** The source assumes X forward, Y right, Z up, left-handed, centimetres. Instead of rewriting each axis site (the animation approach), `src/frame.cpp` maps host data into exactly that frame, **centred on the vehicle**, and maps results back (§8). Inside `epic/` there are no axis or unit edits, and nothing reads `ages_space`. This keeps the port close to the source and fixes float precision far from the origin.
5. **Units.** Scene quantities are in host units (positions, lengths, velocities, forces, torques). Tuning constants with a physical unit are SI and labelled (N·m, N/m, N/rad, N, m², m/s). Inside, the sim keeps the source's centimetre units and tuned constants (thresholds, `K = 0.4`, the 0.05 slip floors) as they are.
6. **Force suspension in 1.0**, exactly the source's non-constraint path. The source's constraint suspension with a hard stop exists only for skeletal vehicles. Porting `PBDSuspensionConstraints` belongs to `phys` (M4), not here.
7. **The setup is part of the state blob**, so after a hot-swap the host does not re-create vehicles. The dynamic state is the source's network rollback set (wheel spin and angle, suspension history, engine speed) plus gear, input smoothing, sleep and external torques. The same blob serves replay and rollback.
8. **Source quirks are kept**, with deliberate deviations recorded in §2.4 and `docs/SOURCES.md`: the aerofoil offset scale bug, the gravity source, the two-spring mass split and the default shift point.
9. **Determinism.** Trig goes through `ages::dmath`; the missing functions (`atan`, `asin`, `acos`, `exp`) are built in our own `src/vmath.hpp` on top of it. No fast-math, fixed iteration order. `AGES_CAP_DETERMINISTIC` is set only after the cross-OS blob comparison passes.

---

## 1. Scope and milestones

| M | Content | Exit test |
|---|---|---|
| M1 | Core sim port + `VehicleSim` + ABI glue; CLI flat-ground scenarios | ctest part tests; CLI rest, 0–100 km/h, braking, cornering, gear sequence |
| M2 | Aero, aerofoils, thrusters, arcade, input rate, sleep; state blob; hot-swap | `swaptest vehicle` bit-identical; space invariance in 3 spaces + far origin |
| M3 | Unity binding: components, setup assets, editor tools, `WheelCollider` import, sample, validators | validators `AGES-PASS`; 64 vehicles at 60 Hz |
| M4 | `phys` backend (needs `phys` M2): drive a `phys` body; a RANGE-safe wheel query provider and the suspension hard-stop constraint added to `phys` | same CLI scenarios on a `phys` body |
| M5 (optional) | Modular drivetrain: torque tree, clutch, electric motor, wheel inertia, as a flat module array (no type registry, no cluster unions) | torque-split and clutch tests |

Out of scope: UE's movement-component and pawn classes, replication and network prediction (the state blob gives an engine its own path), skeletal wheel bones (the binding moves wheel transforms), the `AnimNode` wheel controllers, editor modules, Blueprint API, debug draw.

---

## 2. Port map (UE 5.9 → AGES)

Verdicts: **PORT** = ported nearly line for line into `epic/`; **ADAPT** = ported, but the UObject/particle layer is replaced by our types; **OWN** = our code; **ENGINE** = done by the host binding; **SKIP** = not used; **LATER** = a later milestone. Lines include headers.

### 2.1 Sim maths (`Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore`) → `native/systems/vehicle/epic/core/`

| Source (`Public/*.h` + `Private/*.cpp`) | Lines | Verdict | Target |
|---|---|---|---|
| `VehicleUtility` | 633 | PORT | `vehicle_utility.{hpp,cpp}`: unit conversions, `FGraph`, `FNormalisedGraph`, `FVehicleUtility`, `FTimeAndDistanceMeasure`, `FPerformanceMeasure` (used by CLI tests) |
| `WheelSystem` | 765 | PORT | `wheel.{hpp,cpp}`: `FSimpleWheelConfig`, `FSimpleWheelSim`, `FAxleConfig`/`FAxleSim` |
| `TireSystem.h` | 70 | PORT only what `WheelSystem` uses | `wheel.hpp` |
| `SuspensionSystem` | 298 | PORT | `suspension.{hpp,cpp}` |
| `SuspensionUtility` | 312 | PORT | `suspension_utility.{hpp,cpp}`: sprung masses (1, 2, N springs), natural frequency, damping |
| `EngineSystem` | 258 | PORT | `engine.{hpp,cpp}` |
| `TransmissionSystem`, `TransmissionUtility` | 515 | PORT | `transmission.{hpp,cpp}` (+ differential, torque split) |
| `SteeringSystem`, `SteeringUtility` | 351 | PORT | `steering.{hpp,cpp}` (single angle, angle ratio, Ackermann) |
| `AerodynamicsSystem` | 128 | PORT | `aerodynamics.{hpp,cpp}` |
| `AerofoilSystem` | 272 | PORT | `aerofoil.{hpp,cpp}` |
| `ThrustSystem` | 161 | PORT | `thrust.{hpp,cpp}` |
| `ArcadeSystem` | 205 | PORT | `arcade.{hpp,cpp}` (torque control, target rotation, stabilize configs) |
| `VehicleSystemTemplate.h` | 41 | PORT | folded into each part (`Setup()`/`AccessSetup()`) |
| `SimpleVehicle.h` | 198 | ADAPT | `simple_vehicle.hpp`: fixed-capacity arrays (`AGES_VEHICLE_MAX_*`) instead of `TArray`/`TUniquePtr` |
| `SimModule/*` (34 files) | 6.4k | LATER (M5) | — |
| `ChaosVehiclesEngine` module | 86 | SKIP | module boilerplate |

About 4.2k lines ported in M1–M2.

### 2.2 Per-step simulation (`Engine/Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles`) → `native/systems/vehicle/epic/sim/`

| Source | Lines | Verdict | What is taken |
|---|---|---|---|
| `ChaosVehicleMovementComponent.{h,cpp}` | 3.4k | ADAPT ~0.9k | `FVehicleState::CaptureState`; `UChaosVehicleSimulation` (`ApplyAerodynamics`, `ApplyAerofoilForces`, `ApplyThrustForces`, `ApplyTorqueControl`, base `ApplyInput`); `FVehicleInputRateConfig::InterpInputValue`/`CalcControlFunction`; throttle/brake/steering input calculation; gear auto-selection in `UpdateState`; `ProcessSleeping`; `Fill*Setup` for aerofoils, thrusters, aerodynamics; constructor defaults. The rest (component, replication, network prediction, debug draw, async marshalling, Blueprint API) is SKIP |
| `ChaosWheeledVehicleMovementComponent.{h,cpp}` | 4.0k | ADAPT ~1.3k | `UChaosWheeledVehicleSimulation`: `UpdateState`, `ApplyInput`, `ProcessMechanicalSimulation`, `ApplySuspensionForces`, `ProcessSteering`, `ApplyWheelFrictionForces`, `FillOutputState`, trace start/end of `PerformSuspensionTraces` (the traces themselves become host queries); `FWheelState::CaptureState`; `SetupVehicle`/`SetupSuspension` (sprung masses, damping from ratio, resting force); `Fill{Engine,Transmission,Steering,Differential}Setup`; wheel-track dimensions. SKIP: replication, skeletal fix-up and constraint creation (M4), debug draw |
| `ChaosVehicleWheel.{h,cpp}` | 602 | ADAPT ~0.2k | defaults, `FillWheelSetup`, `FillSuspensionSetup` (authoring → internal) |
| `DeferredForces.{h,cpp}` | 267 | ADAPT | accumulate into net force, torque and angular acceleration about the centre of mass instead of applying to a particle |
| `VehicleAnimationInstance.{h,cpp}` | 251 | ADAPT ~40 | wheel visual offsets (spin, steer, `-SuspensionAxis * SuspensionOffset`) → `SimWheelOut.local` |
| `AnimNode_WheelController`, `AnimNode_StageCoachWheelController` | 414 | SKIP | the binding moves wheel transforms |
| `ChaosVehicleManager*`, `…AsyncCallback` | 1.4k | read only | step order (`OnPreSimulate_Internal`); replaced by our frame pattern |
| `WheeledVehiclePawn`, `ChaosVehiclesPlugin`, `SnapshotData.h` | 277 | SKIP | |

### 2.3 Read only

- `Engine/Plugins/Experimental/ChaosModularVehicle/Source/{ChaosModularVehicle,ChaosModularVehicleEngine}` (65 files, 8.9k lines): how modules are wired and stepped, for M5. Only `SuspensionSimModule` (493 lines) would be ported, in M5. The cluster-union and geometry-collection parts are never ported.
- `Engine/Source/Runtime/Experimental/Chaos/{Public,Private}/Chaos/PBDSuspensionConstraint*`, `SuspensionProperties.inl` (1.1k): the hard-stop constraint, handed to the `phys` side for M4.

### 2.4 Deviations from the source (recorded in SOURCES.md by the porting track)

1. **Aerofoil offset.** `ApplyAerofoilForces` multiplies `Setup().Offset` by `MToCmScaling()`, but `FillAerofoilSetup` stores a centimetre offset (`LocateBoneOffset`). So UE places aerofoils 100× too far from the centre. Our offset is in host units, converted to cm once. Without this fix, any non-zero offset gives absurd torques.
2. **Gravity.** The source reads the world's `GravityZ`. We take `ages_vehicle_step_desc.gravity` and use its component along `-up` in the sim frame (`-g_s.z`). For a host whose gravity points along `-up` (all three test spaces), this is the same.
3. **Engine braking rest threshold.** Engine braking applies above 1 mm/s of forward speed; the source uses 1e-8 cm/s, which at rest is float noise (the brake torque differed between host spaces).

Quirks kept on purpose (tests pin them): the mechanical sim reads the RPM of the **last** driven wheel; `FGraph::Add` updates `BoundsY` from X; a sphere trace starts one radius back along the trace and its `Distance` is used as the suspension length unchanged; `Preload` is unused by force suspension; the engine-braking flag compares N·m with N·cm.

---

## 3. Libraries and folders

```
native/systems/vehicle/
  include/ages/ages_vehicle.h          ABI (our code)
  src/                                 our code (MIT)
    vehicle_sim.hpp                    internal contract (committed by the ours)
    vmath.hpp                          sim-frame maths on ages_vec3/ages_quat: quat rotate/unrotate, FindBetweenNormals,
                                       axis-angle, atan/asin/acos/exp on ages::dmath
    plugin.cpp                         ages_plugin_get, desc, API table, query keys
    world.cpp world.hpp                worlds, handle tables (index + generation), step slots, events
    frame.cpp frame.hpp                host space <-> sim frame, desc geometry conversion
    state.cpp                          state blob chunks VWLD/VVEH/VDYN/VEVT
    alloc.cpp                          sim_alloc/sim_free over ages_host_api
  epic/                                derived (UE EULA), compiled automatically by ages_add_system
    core/*.hpp *.cpp                   §2.1
    sim/vehicle_sim.cpp                VehicleSim::Impl and methods
    sim/wheeled_simulation.{hpp,cpp}   the step order
    sim/vehicle_input.{hpp,cpp}        input rate, throttle/brake logic, gear selection, sleep
    sim/setup.{hpp,cpp}                ages_vehicle_desc (sim-frame geometry, SI) -> part configs; defaults
    sim/deferred_forces.{hpp,cpp}      net force accumulator
  tests/                               ctest sources (our code; each links the system objects)
  CMakeLists.txt                       ages_add_system(vehicle SOURCES src/*.cpp TESTS tests/*.cpp)
native/hosts/cli/scenarios_vehicle.c   CLI scenarios + swaptest hook
Packages/com.twest.ages.vehicles/      Unity binding
```

- Internal namespace `ages::vehicle` everywhere. Ported types drop the `F`/`U` prefix and the word "Simple" (`FSimpleWheelSim` → `WheelSim`, `FSimpleWheelConfig` → `WheelConfig`, `FSimpleEngineSim` → `EngineSim`, `FAckermannSim` → `AckermannSim`, `FSimpleWheeledVehicle` → `WheeledVehicle`, `UChaosWheeledVehicleSimulation` → `WheeledSimulation`). **Methods and fields keep their source names** (`Simulate`, `SetDriveTorque`, `SpringRate`, `Omega`), so a port can be diffed against the source and the port can code against our names from day one.
- No `TArray`, `TUniquePtr`, `FName`, `UObject`, or exceptions. Fixed-capacity arrays sized by `AGES_VEHICLE_MAX_*`. Memory only via `sim_alloc` in `configure()`.
- Floats throughout (the source uses `FVector` in double precision; the vehicle-centred sim frame (§8.3) keeps values small enough for float).
- The library links `ages_core` only. `readelf -d` NEEDED is libc/libm only.

---

## 4. Data model

### 4.1 Objects

- **World** (`ages_vehicle_world`): an `ages_space` (fixed for its life), a handle table, the current step's slot list, an event queue. Up to 64 worlds per context.
- **Vehicle** (`ages_vehicle_handle`): a copied setup (`ages_vehicle_desc` with its sub-structs and curves, in ABI units), a `VehicleSim`, the last step's outputs, a user value.
- **Curves** are inline (`ages_vehicle_curve`: points + count), copied at create. There are no curve handles: setups are small and self-contained, which keeps the state blob simple.

### 4.2 Setup structs (ABI units)

`ages_vehicle_desc` → wheels[], engine, transmission, steering, aerofoils[], thrusters[], arcade, input. Null sub-pointers mean defaults (or "off" for arcade, "no engine" for engine). The ABI → sim conversion splits between tracks:

| Kind of field | Converted by | How |
|---|---|---|
| geometric (positions, offsets, axes, radius, width, travels) | `frame.cpp` | into the vehicle sim frame, × k (lengths), axes by basis |
| SI tuning (N·m, N/m, N/rad, N, m², m/s, degrees) | `setup.cpp` | to the source's internal units, below |

| ABI field | Internal (source) value |
|---|---|
| `spring_rate` N/m | `SpringRate` = same number (kg/s², unit-free across cm/m). Note: UE's authoring value is N/cm-like (`MToCm(250)` = 25 000), so a UE setup of 250 is 25 000 N/m here |
| `cornering_stiffness` N/rad | `CorneringStiffness` = × 100 (N → kg·cm/s²). UE authoring 1000 (× 10 000 inside) = 100 000 N/rad here |
| `lateral_slip_graph` y in N | × 100 |
| `slip_threshold`, `skid_threshold` m/s | × 100 (cm/s) |
| `max_brake_torque`, `max_handbrake_torque`, engine torques N·m | unchanged (the source applies `TorqueMToCm` at use) |
| `max_thrust_force` N | × 100 (the source's `MToCm(MaxThrustForce)`) |
| `drag_area` m², aerofoil `area` m² | unchanged (the source works in m² and m/s for aero) |
| `stop_threshold`, `wrong_direction_threshold`, `sleep_threshold` m/s | × 100 |
| `steering.speed_curve` x m/s | resampled to the source's MPH axis (× 2.23694) |
| torque, steering and slip curves | resampled to the source's 21-point graphs exactly as `Fill*Setup` does |

### 4.3 Defaults (`desc_defaults`; ABI units; from the 5.9 constructors)

| Struct | Defaults |
|---|---|
| vehicle | flags 0, differential RWD, front_rear_split 0.5, drag_coefficient 0.3, downforce_coefficient 0.3, drag_area 2.52 m² (the source's `ChassisWidth` 180 cm × `ChassisHeight` 140 cm, `Cm2ToM2`), sleep_threshold 0.1 m/s, sleep_slope_limit 0.866 |
| wheel (geometric fields in metres, see below) | radius 0.32, width 0.20, mass 20, suspension_axis (0,0,0) = −up, max_raise 0.10, max_drop 0.10, spring_rate 25 000, preload 50 (as authored), damping_ratio 0.5, wheel_load_ratio 0.5, rollbar 0.15, smoothing 0, cornering_stiffness 100 000, friction_multiplier 2, side_slip_modifier 1, slip/skid thresholds 0.2, max_steer 50°, brake 1500 N·m, handbrake 3000 N·m, max_wheelspin 30 rad/s, flags BRAKE, axle UNDEFINED, sweep RAY, combine NONE |
| engine | max_torque 300, max_rpm 4500, idle 1200, brake_effect 0.05, rev_up_moi 5, rev_down_rate 600, curve not set |
| transmission | automatic, auto-reverse, forward ratios {2.85, 2.02, 1.35, 1.0}, reverse {2.86}, final 3.08, up 4000 (5.9 default is 4500 = max_rpm, never reached), down 2000, change 0.4 s, efficiency 0.9 |
| steering | angle ratio, 0.7, curve (0,1) (20,0.8) (60,0.4) (120,0.3) in MPH, given here as m/s (0, 8.94, 26.82, 53.64) |
| aerofoil | fixed, offset 0, up (0,0,−1)→ −up as in the 5.9 config, area 1, camber 3, control 0, stall 16, multipliers 1 |
| thruster | fixed, offset 0, axis forward, force 0, control 0 |
| arcade | all flags off and every scaling 0, except torque_rotation_damping 0.02, target_rotation_damping 0.2, altitude_hold 4, position_hold 8 |
| input | rise/fall: throttle 6/10 linear, brake 6/10 linear, steering 2.5/5 squared, handbrake 12/12 linear, pitch, roll and yaw 6/10 linear; idle_brake 0, stop 0.1 m/s, wrong_direction 1.0 m/s, flags `DRIVE_REVERSE_AS_BRAKE` (throttle-as-brake and park off) |

Wheel defaults: hosts normally fill wheels from their own assets. Because "host units" needs a world, `desc_defaults` for a wheel fills geometric fields in metres. The binding converts.

### 4.4 Per-step data (ABI)

- In: `ages_vehicle_step_desc` (dt, gravity, `count` slots: handle, `ages_vehicle_input`, `ages_vehicle_body`).
- Library → host: `ages_vehicle_wheel_query` per wheel (origin, radius, direction, distance; distance 0 = skip).
- Host → library: `ages_vehicle_wheel_hit` per wheel (contact point, distance, normal, friction, flags, surface id).
- Out: `ages_vehicle_body_force` per slot; `ages_vehicle_wheel_state` per wheel; telemetry and events on request.
- Wheels are laid out by `step_begin`: slot i owns `[first_wheel[i], first_wheel[i] + wheel_count)`. Queries, hits and wheel states are dense arrays of `wheel_total` elements, so the host can hand them straight to a batch trace API.

### 4.5 Internal contract (`src/vehicle_sim.hpp`)

`VehicleSim` per vehicle: `configure(desc_in_sim_units, keep_dynamic)`, then per step `begin` → `queries` → `simulate` → `events`; plus `telemetry`, `wheels`, `reset`, `set_external_torques`, `save`/`load` of `SimDynamic`. Sim-frame types reuse `ages_vec3`/`ages_quat`, so `ages::core` helpers apply. We call only this; We implement it on our parts. Changes go through our code (the file says how).

### 4.6 Events

`step_end` turns each slot's `SimStepEvents` into `ages_vehicle_event`s in slot order: gear change (from → to), contact begin/end per wheel in wheel order (with the surface id), sleep, wake. The queue is bounded by `event_capacity` (default 4096). When full, the oldest are dropped and a warning is logged once per step.

---

## 5. The C ABI

`ages_vehicle_api` has 15 functions (`AGES_VEHICLE_API_MAJOR 1`, `MINOR 0`):

| Function | Class | Notes |
|---|---|---|
| `world_create`, `world_destroy` | MAIN | the space is validated (unit, orthogonal axes, handedness agrees with `right = ±cross(up, forward)`, `meters_per_unit > 0`) |
| `desc_defaults` | READ | §4.3 |
| `vehicle_create`, `vehicle_destroy`, `vehicle_set_desc`, `vehicle_reset`, `vehicle_set_wheel_torques` | MAIN | setups validated whole: counts within limits, finite values, curves sorted, gear counts ≥ 1, unit axes; `AGES_ERR_INVALID_ARG` otherwise, and nothing changes |
| `step_begin` | MAIN | copies inputs and bodies, lays wheels out, runs `VehicleSim::begin` per slot (capture, input smoothing, gear requests) |
| `wheel_queries_range` | RANGE | `VehicleSim::queries`, mapped to host space |
| `simulate_range` | RANGE | hits mapped in, `VehicleSim::simulate`, forces and wheel states mapped out |
| `step_end` | MAIN | events, sleep bookkeeping; `AGES_ERR_STATE` if a slot was skipped |
| `vehicle_get_telemetry`, `vehicle_get_wheels` | READ | last step |
| `events_drain` | MAIN | |

Rules (ARCHITECTURE §1–§5): the API table starts with `size, version`; every function takes the context first and returns `ages_result`; handles are `{uint64_t id}` (index + generation); RANGE functions take no by-value struct over 8 bytes (handles only), never call back, never allocate. Extensible structs (`world_desc`, `vehicle_desc`, `step_desc`, `telemetry`) start with `size, version`. Arrays of setup structs and per-step structs are versioned by `AGES_VEHICLE_API_MINOR`. A new minor version only appends functions and fields.

`desc->query` keys: `max_worlds`, `max_vehicles`, `max_wheels`, `max_curve_points`, `max_forward_gears`, `max_reverse_gears`, `max_aerofoils`, `max_thrusters`.

Capabilities: `AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS`, and `AGES_CAP_DETERMINISTIC` after §10.2.

### 5.1 Frame pattern (host side)

```
step_begin(world, {dt, gravity, n, handles, inputs, bodies}, first_wheel, &wheel_total)
parallel over slots: wheel_queries_range(world, b, e, &queries)          // RANGE
host: batch traces (ray or sphere per query; distance 0 = write flags 0)
parallel over slots: simulate_range(world, b, e, &hits, &forces, &wheels) // RANGE
host: per slot apply forces[i]: force (at COM), torque, angular_acceleration (ignoring inertia)
step_end(world); events_drain(world, …)
```

The host must apply the forces in the same physics step the body state was read from, and only then advance its physics. A host may run all slots in one range call; results do not depend on how the slots are split.

---

## 6. Threading

- No threads, no host `parallel_for`. `step_begin`/`step_end` are MAIN; the two range calls are RANGE over disjoint slot ranges. Each `VehicleSim` touches only its own data, so ranges run in parallel safely.
- **No allocation on RANGE paths.** `VehicleSim::configure` allocates everything once (`sim_alloc`). The world's step arrays (slot list, first-wheel offsets, per-slot event records) grow in `step_begin` (MAIN) only.
- Determinism: dmath trig and our `vmath` on top of it, `-ffp-contract=off`, no fast-math, slots in host order, wheels in setup order. Results are independent of the range split (tested).

---

## 7. Hot-swap and state

Swap sequence (ARCHITECTURE §3): new image `init` → `state_load(old blob)` → handles stay valid. Nothing needs re-registering: setups are in the blob.

| Chunk | Flags | Content |
|---|---|---|
| `VWLD` | required | per world: handle id, `ages_space`, capacities, handle table (free list, generations) |
| `VVEH` | required | per vehicle: handle id, world id, user, setup copy (desc, sub-structs, curve points) in ABI units |
| `VDYN` | required | per vehicle: `SimDynamic` field by field (little-endian, fixed order), last body force, last wheel states, last telemetry |
| `VEVT` | optional | undrained events |

- `state_save` between `step_begin` and `step_end` returns `AGES_ERR_STATE`. The host saves between steps.
- On load, each vehicle is re-`configure`d from its saved setup, which is a pure function of the setup and space. Then `VehicleSim::load` restores the dynamic state. Bad values give `AGES_ERR_CORRUPT_DATA`: gear outside the setup, wheel count mismatch, non-finite floats, counts over limits.
- Schema 1 has no history to migrate. Round-trip tests: save → load into a fresh context → save is byte-identical, and the next steps equal the unswapped run bit for bit (§10).

---

## 8. Axis and unit rules (enforced)

The source assumes X forward, Y right, Z up, left-handed, centimetres. Unity is Y-up, Z-forward, X-right, left-handed, metres. Godot is Y-up, −Z-forward, right-handed, metres. The library must give the same physical result in all three.

### 8.1 The sim frame

Let `f, r, u` be `ages_space.forward/right/up` and `k = 100 · meters_per_unit` (host units → cm). Let `h = +1` if the host is left-handed like the source (`r = cross(u, f)` in component form: check `dot(cross(u, f), r) > 0`), else `−1`. For a step, let `o` be the chassis body position (host units). Then, in `src/frame.cpp` only:

| Quantity | Host → sim | Sim → host |
|---|---|---|
| position p | `k · (dot(p−o, f), dot(p−o, r), dot(p−o, u))` | `o + (x·f + y·r + z·u) / k` |
| direction, velocity, acceleration, force v (polar) | `k · (dot(v,f), dot(v,r), dot(v,u))` (no k for unit directions) | `(x·f + y·r + z·u) / k` |
| angular velocity, angular acceleration ω (axial) | `h · (dot(ω,f), dot(ω,r), dot(ω,u))` | `h · (x·f + y·r + z·u)` |
| torque τ (axial, kg·u²/s²) | `h · k² · (…)` | `h · (…) / k²` |
| rotation q | `q_s.xyz = h · (dot(q.xyz,f), dot(q.xyz,r), dot(q.xyz,u))`, `q_s.w = q.w` | inverse of the same |
| vehicle-local setup vectors | same as world vectors (the setup is in the host's space at identity pose) | — |

Axial vectors and quaternion vector parts take `h` because a mirrored basis reverses the sense of rotation. Steering is "+ toward right" in both frames, so it needs no sign.

### 8.2 Rules

1. **Nothing in `epic/` reads `ages_space`, `meters_per_unit` or the frame helpers.** The ported code sees only sim-frame values. Its literal axes (`FVector(0,0,1)` world up, local Z suspension force, `.Z` heights, the X/Y sprung-mass plane) are correct as written.
2. **Every ABI value crosses `frame.cpp` exactly once**, in or out. Tuning conversions (§4.2) live in `epic/sim/setup.cpp` and do not touch axes.
3. **Grep gate** `scripts/check_vehicle_frame.sh`: fails if any file under `native/systems/vehicle/epic/` mentions `ages_space`, `meters_per_unit`, `frame.hpp` or `handedness`; or if any file under `native/systems/vehicle/src/` other than `frame.*` mentions `meters_per_unit` or reads `space.` members.
4. **Space-invariance test** (`tests/test_space_invariance.cpp`, linking the system objects): the same scenarios (rest, accelerate, brake, corner, airborne, aerofoil craft) run in four host setups: UE-like Z-up LH cm, Unity-like Y-up LH m, Godot-like Y-up RH m, and Unity-like with the vehicle 50 km from the origin. A shared test integrator steps the body, and inputs are mapped by the basis change and scale. Mapped-back trajectories, forces and wheel states must agree within 1e-4 relative (1e-3 for the far-origin case, which is compared with a near-origin run given the same float-rounded positions: 50 km out a float position has about 4 mm steps), and contact flags and gears must match exactly.

### 8.3 Precision

Centring the sim frame on the chassis keeps world positions small (a few hundred cm), so float suspension lengths stay sub-millimetre anywhere in a large host world. The source relies on double-precision `FVector` for this.

**Far-origin limit** : the ABI carries float positions, so about 50 km from the host origin they move in steps of about 4 mm, which shows as force noise of a few percent of the vehicle's weight. About 50 km is the documented limit. The space-invariance test's far case compares with a near-origin run given the same rounded positions.

---

## 9. Unity binding (`com.twest.ages.vehicles`)

Depends on the binding core (`com.twest.ages`, loader and `gen_bindings.py`). Unity 6000.7, Burst, Collections, Mathematics.

### 9.1 Assets (ScriptableObjects)

| Asset | Content | Native |
|---|---|---|
| `VehicleSetupAsset` | chassis aero, differential, flags, sleep; references to engine/transmission/steering/arcade/input assets; aerofoil and thruster lists (serializable structs) | `ages_vehicle_desc` |
| `WheelSetupAsset` | one wheel type: radius, width, mass, suspension, tyre, brakes, flags, sweep shape; `AnimationCurve` lateral slip (optional) | `ages_vehicle_wheel_desc` (position comes from the wheel component) |
| `EngineSetupAsset` | max torque, RPMs, braking, rev rates; `AnimationCurve` torque (x RPM, y N·m) | `ages_vehicle_engine_desc` |
| `TransmissionSetupAsset`, `SteeringSetupAsset` (`AnimationCurve` speed m/s → scale), `ArcadeSetupAsset`, `InputResponseAsset` | as the native structs | |

`AnimationCurve`s are baked to 32 evenly spaced points (≤ `AGES_VEHICLE_MAX_CURVE_POINTS`). Inspectors show units on every field, and a "UE values" foldout converts from UE authoring units (spring × 100, cornering × 100, cm → m).

### 9.2 Components

- `AgesVehicleWorld`: one per scene, created on demand. It owns the native world (Unity space: up Y, forward Z, right X, LH, 1 m), runs in `FixedUpdate` at execution order −100, and drives every enabled vehicle per step: gather bodies → `step_begin` → queries job (Burst, RANGE) → `RaycastCommand`/`SpherecastCommand` batches → hit fill → simulate job (Burst, RANGE) → `Complete` → apply forces → `step_end` → events. Hits map `colliderInstanceID` to friction and surface id through a cache filled on the main thread. The cache uses `AgesVehicleSurface` if present, else `PhysicsMaterial.dynamicFriction`, else 0.7.
- `AgesWheeledVehicle`: needs a `Rigidbody`. Holds the setup asset and its wheels, the input API (`Throttle`, `Brake`, `Steering`, `Handbrake`, `Pitch`/`Roll`/`Yaw`, `ShiftUp`/`ShiftDown`/`SetGear`, `Parking`), telemetry and C# events (gear changed, wheel contact, sleep/wake). It applies `AddForce(force)`, `AddTorque(torque)` and `AddTorque(angular_acceleration, ForceMode.Acceleration)`, and wakes or allows sleep from the force flags. A setup edit in Play Mode calls `vehicle_set_desc`.
- `AgesVehicleWheel`: on each wheel visual. Its rest position defines the wheel position. It applies `wheel_state.local` in `Update`, interpolated between fixed steps, and offers the per-wheel state.
- `AgesVehicleSurface`: optional, on colliders: friction and surface id overrides.
- `AgesVehicleInputSystem`: optional, compiled only when `com.unity.inputsystem` is present (asmdef `versionDefines`). Gamepad/keyboard → inputs.

### 9.3 Editor tools

- Scene gizmos per wheel: radius and width disc, suspension travel (raise/drop), trace ray or sphere, contact point and force in Play Mode.
- `Tools/AGES/Vehicle Telemetry`: RPM, gear, speed, per-wheel load, slip, skid and contact, with a scrolling graph; selection follows the active vehicle.
- Setup validation in the inspector: warns on no torque curve with driven wheels, a centre of mass above the wheel centres, asymmetric axles, a spring too soft for the sprung mass (static sag > travel), and a wheel radius larger than the drop.
- `Tools/AGES/Vehicles/Convert WheelCollider Rig` (§9.4).

### 9.4 Import from `WheelCollider` rigs

Per `WheelCollider`: create an `AgesVehicleWheel` at its centre plus a `WheelSetupAsset`:

| WheelCollider | AGES |
|---|---|
| radius, mass | radius, mass |
| `suspensionDistance`, `suspensionSpring.targetPosition` t | max_drop = t · distance, max_raise = (1 − t) · distance |
| `suspensionSpring.spring` | spring_rate (N/m) |
| `suspensionSpring.damper` d | damping_ratio = d / (2·√(spring · sprung mass)) |
| `sidewaysFriction.stiffness`, extremum | cornering_stiffness ≈ stiffness × extremumValue × sprung weight / extremumSlip (rad), clamped; flagged "approximate" |
| `forwardFriction.stiffness` | friction_multiplier ≈ stiffness × 2 |
| `forceAppPointDistance` | suspension_force_offset along up |

The vehicle gets a default `VehicleSetupAsset` (RWD, default engine and transmission). Steered wheels are those with a non-zero `steerAngle` in the scene, or the front axle. The converter disables the `WheelCollider`s (an option removes them) and logs the approximations.

### 9.5 Test sample (`Packages/com.twest.ages.vehicles/Samples~/VehicleSample`, validators under `Tests/`)

- Built by an editor script from primitives, so there are no art assets: a flat pad, a 10° ramp, a banked curve, a bump strip, and a low-friction patch with an `AgesVehicleSurface`. Vehicles: a sedan (4 wheels, RWD, automatic), a 6-wheel truck (AWD), and a thruster/aerofoil glider for aero.
- Drive with keyboard or gamepad; a HUD shows speed, gear and RPM.
- Batch validators (`-executeMethod Ages.Vehicles.Tests.VehicleValidators.RunAll`, logging one `AGES-PASS`/`AGES-FAIL` per check):
  1. **rest**: the sedan settles; static sag within 5% of `m·g/(4·k)`; speed < 0.01 m/s after 5 s; it sleeps.
  2. **accelerate**: 0–100 km/h time within ±10% of the CLI reference for the same setup on the test integrator. Unity's body differs, hence the wider band than native.
  3. **brake**: 100 → 0 km/h distance within ±10% of the CLI reference.
  4. **corner**: steady-state radius at fixed steer within ±10%.
  5. **gears**: automatic shifts 1 → 2 → 3 under full throttle; reverse after a stop with brake held (auto-reverse).
  6. **hot-swap**: swap the library mid-drive; position differs from a no-swap run by < 1 cm after 2 s.
  7. **scale**: 64 sedans; main-thread vehicle time < 1 ms per step at 60 Hz (logged; fails above 3 ms).
  8. **import**: convert a `WheelCollider` test rig; it drives and passes **rest**.
- 

---

## 10. Tests

### 10.1 Native (ctest `ages_vehicle_*`, plus CLI scenarios)

- **Parts**, against values computed by hand from the 5.9 formulas in the test: wheel brake clamp and lock, friction circle clip, slip angle fold, ABS/TC, airborne spin limit; suspension spring/damper, compression vs rebound, smoothing ring; sprung masses (symmetric 4-wheel = M/4, 3-wheel, N-wheel); engine torque curve and rev up/down; automatic shifting and change time; differential splits; Ackermann angles for a known geometry; aero drag/downforce; aerofoil lift/drag around stall; thrust; graphs.
- **Vehicle**, `VehicleSim` on a test rigid-body integrator over an analytic ground plane: rest sag, 0–100 km/h, braking distance, steady cornering, gear sequence, sleep after the threshold steps and wake on input, airborne. The source's performance measures (`FPerformanceMeasure`) report the numbers. Golden numbers are recorded in the test the first time and changed only with a reason in the commit message.
- **Unity references**, `test_unity_reference.cpp`: the Unity sedan and the drive scripts of `VehicleValidators` at 60 Hz on the test body pin 0–100 km/h time, 100–0 distance and corner radius (±1 %); the Unity checks compare with the same numbers (±10 %).
- **Glue**: desc validation (NaN, counts over limits, null pointers, unsorted curves) → `AGES_ERR_INVALID_ARG` with no change; handles stale after destroy; range-split independence (one call vs many vs 4 `std::thread`s → bit-identical); state round trip byte-identical; corrupt blob fuzz (truncation, bit flips, huge counts) → `AGES_ERR_CORRUPT_DATA` and no crash; space invariance (§8.2); grep gate.
- **CLI** (`native/hosts/cli/scenarios_vehicle.c`): the `vehicle` scenario (8 vehicles on a plane and a ramp, scripted inputs, a small C rigid-body integrator) and `swaptest vehicle` (5000 frames, swap every 50; must match the no-swap run bit for bit), which `scripts/test_native.sh` runs automatically for every system with a scenario. The CLI host's space is right-handed Z-up, so it exercises `h = −1`. `test_native.sh` also gets the grep gate item.
- `readelf -d native/out/linux-release/libages_vehicle.so`: NEEDED libc/libm only.

### 10.2 Cross-OS

Run the CLI scenarios on the MinGW build (when Windows is available) and compare state blobs. Set `AGES_CAP_DETERMINISTIC` only when they match.

---

## 11. Licence, names and records

### 11.1 Folders

Derived code lives only in `native/systems/vehicle/epic/`. Each file starts with the ARCHITECTURE §1a header, naming 5.9.0, the commit and the original path(s), above Epic's two untouched lines (`// Copyright Epic Games, Inc. All Rights Reserved.` and the EULA line). No MIT or other licence goes on derived files, and no restrictions are added. `src/`, the ABI header, tests, the CLI scenario, scripts and all C# are ours (MIT). No GPL/LGPL anywhere. Nothing from the SCOPE-ALL off-limits list is involved.

### 11.2 SOURCES.md

SOURCES lists what was read. Each ported file is added there (UE path, tag and commit, what changed, including §2.4).

### 11.3 Names

No "Chaos", "Unreal" or other Epic product names in packages, namespaces, types, files, menus or UI. Types are `Ages.Vehicles.*`, `ages::vehicle::*`; menu `Tools/AGES/…`. Docs may say "UE-style" when comparing.

---

## 13. Third-party

None. The vehicle modules have no third-party code (no `.tps` files), and the library needs none.

---

## 14. Risks and open questions

1. **Feel parity on Unity rigid bodies** (SCOPE-ALL top risk). PhysX integrates differently from the source's solver: inertia from colliders, sub-stepping, contact softness on the chassis. Mitigation: the maths is ported exactly and tested on our integrator; Unity validators use wider bands; the binding exposes centre-of-mass and inertia-scale overrides on `AgesWheeledVehicle` (the source has `CenterOfMassOverride` and `InertiaTensorScale`), applied to the `Rigidbody`, not to the library.
2. **No UE reference run.** Golden values come from our own port, not from UE. A UE capture of the same setup (0–100 time, braking distance, sag) would confirm parity. This is an open item.
3. **Force suspension can bottom out** on hard landings, as in the source's non-skeletal path. The hard stop arrives with the `phys` constraint (M4). For Unity before that, the binding can add a `Rigidbody` collider under the chassis.
4. **Frame adapter correctness** is the single point for all axis and unit handling. The space-invariance test with a mirrored (RH) space and a far origin is the guard, and it must cover every output field.
5. **Aerofoil offset deviation** (§2.4). Any UE setup with aerofoil offsets behaves differently here (correctly). Noted in the importer docs.
6. **`phys` additions for M4** (decision for the `phys` ours): (a) a RANGE-safe wheel query provider, layout-compatible with `char_query_provider`, so `phys` worlds can answer wheel traces without a host round trip; (b) a suspension constraint with a hard stop, ported from `PBDSuspensionConstraints`.
7. **Modular drivetrain scope** (M5): owner to decide whether it is wanted at all.
8. **Shared files touched** (one line each, so the new package works end to end): the `gen_bindings.py` `SYSTEMS` entry (`vehicle` → `com.twest.ages.vehicles`, `Ages.Vehicles`) and the `scripts/build.sh` package mapping (`vehicle) package=vehicles`). The package skeleton holds the generated binding, so `gen_bindings.py --check` stays clean. The first-system owner should confirm both lines.
9. **Networking.** No network adapter is planned. The state blob holds the rollback set, so a game's own netcode can snapshot and restore vehicles (`state_save` is whole-context; a per-vehicle snapshot API could be added in a minor version if asked).

---
