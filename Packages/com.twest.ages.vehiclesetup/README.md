# AGES Vehicle Setup

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

One-click setup for vehicles from a car or truck model: wheels found by name or by shape, AGES vehicle physics (or Unity wheel colliders), suspension and handling presets for a pickup, a box truck and a bucket truck with a working boom and basket, enter and exit points, and tow and winch attach points.

## Quick start

1. Select the vehicle model in the scene.
2. **GameObject > AGES > Vehicle Setup > Set Up Selected Vehicle**. Or open **Window > AGES > Vehicle Setup > Vehicle Setup**, pick a preset and press **Set up everything**.
3. Press Play and drive with the sliders on the Vehicle Controller inspector, or call `SetInput(throttle, steer)` from your own input code.

No model at hand? **GameObject > AGES > Vehicle Setup > Pickup / Box Truck / Bucket Truck** adds a ready vehicle.

Full guide: `Documentation~/index.md`.
