# AGES Vehicles

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Wheeled vehicle simulation (tyres, suspension, drivetrain, aerodynamics) from the native
`ages_vehicle` library, driving a Unity `Rigidbody`. Requires accepting the Unreal Engine
EULA, including royalties (see `LICENSE-UnrealEngine-EULA.md`).

## Quick start

1. **GameObject > AGES > Vehicles > Sedan** (or Truck 6x6, Glider). Setup assets are saved in
   `Assets/AGES Vehicle Setups`. Add ground: **GameObject > AGES > Vehicles > Test Track**.
2. Enter Play mode. With the Input System package the vehicle takes keyboard and gamepad
   input; from your own scripts set `Throttle`, `Brake`, `Steering` and `Handbrake`.

To build a vehicle by hand: put **Wheeled Vehicle** (it adds a Rigidbody) on the root, add a
child with **Vehicle Wheel** at each wheel centre, and assign a Vehicle Setup and Wheel
Setups (**Create > AGES > Vehicles**).

## Components

| Component | Use |
|---|---|
| Wheeled Vehicle | Inputs, telemetry, events (gear, wheel contact, sleep and wake), `Teleport`, `SetWheelTorques` |
| Vehicle Wheel | Wheel position at rest; moves its visual; per-wheel state |
| Vehicle Surface | Friction and surface id of a collider and its children |
| Vehicle World | The per-scene driver, created on demand |
| Vehicle Input | Keyboard and gamepad (Input System) |

Colliders without a Vehicle Surface use their physics material's dynamic friction, else the
world's default friction (0.7).

## Units

Metres, kilograms, newtons, newton metres, rad/s. Setup inspectors have a **UE values**
foldout that converts from Unreal Engine authoring units.

## Tools

- **Window > AGES > Vehicles > Vehicle Setup**: load per wheel, ride frequency, sag, torque
  curve, speed per gear and warnings with fixes.
- **Window > AGES > Vehicles > Telemetry**: speed, engine, inputs and per-wheel state.
- **Tools > AGES > Vehicles > Validate All**: checks every setup.
- **Tools > AGES > Vehicles > Convert WheelCollider Rig**: select the rig root. Radius, mass,
  travel, spring and damping carry over; cornering stiffness and friction multiplier are
  estimates and need tuning. The plain command disables the
  WheelColliders; **(remove colliders)** deletes them.
- Scene gizmos show each wheel, its travel and, in Play mode, contact and force.

## Hot-swap

Vehicles keep their state when the native library is swapped; no script changes are needed.
