# AGES Vehicle Setup

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Turn a car or truck model into a drivable vehicle in one step.

## What the setup does

Each step is shown in the window with a status chip and a **Fix** button. **Set up everything** runs them all as one Undo step, and running it again changes nothing.

| Step | Result |
|---|---|
| Wheels | Wheels found by name (`wheel`, `tyre`, `FL`, `RR` ...) or, for unnamed models, by shape (round, same size, in pairs). Tyre and rim parts merge, dual rear wheels count as one, spares are ignored. A wide axle mesh that holds both wheels of an axle is split into a left and a right wheel. Scene-view discs show what was found. If your model faces -Z, tick **Forward is -Z**. |
| Body | A Rigidbody and a box collider sized from the body meshes. |
| Physics | AGES vehicle physics (engine, transmission, steering and wheel assets, with each wheel visual re-pivoted to its centre), or Unity wheel colliders. |
| Controller | **Vehicle Controller**: `SetInput(throttle, steer, brake, handbrake)`. Negative throttle brakes, then reverses at standstill. |
| Seats | **Vehicle Seats**: driver on the left, a passenger, exit points beside each door. `TryEnter` and `TryExit` use the nearest free seat and the first exit with room and ground. |
| Attach points | Tow hitch (rear), two recovery eyes (front) and a winch drum, with **Vehicle Tow** and **Vehicle Winch**. |
| Boom | Bucket truck only: **Bucket Boom** wired from parts named Turret, Lower Boom, Upper Boom, Basket and Outrigger, with a basket seat. |

## Presets

| Preset | Mass | Handling |
|---|---|---|
| Pickup | 2,100 kg | Rear-wheel drive, firm suspension, strong brakes. |
| Box Truck | 7,500 kg | Rear-wheel drive, soft ride, slower acceleration. |
| Bucket Truck | 9,500 kg | All-wheel drive, anti-roll bar, boom and outriggers. |

Menus under **GameObject > AGES > Vehicle Setup** add a primitive example of each, ready to drive.

## Bucket boom

`SetInput(turn, raise, extend, outriggers)` moves the turret, lower boom and upper boom within their limits. The basket stays level. The boom only works with the outriggers down, the truck still and not leaning past `maxTilt`. `LockReason` says why it is locked. **Calibrate** works out each part's axis and direction from the model.

## Tow and winch

**Vehicle Tow** attaches the hitch to another vehicle's recovery eye (`AttachNearest`). The rope is a pull-only spring with a force cap and lets go above 1.5 times the eye rating. **Vehicle Winch** reels toward a world point or another body (`AttachToWorld`, `AttachToBody`, `Reel(-1..1)`) within `maxPull`.

## Limits

- The AGES backend needs the AGES Vehicles package. Unity wheel colliders work without a custom setup.
- Mock-up vehicles are made of primitives for testing only.
