# Day cycle sample

Needs the AGES Sky package (`com.twest.ages.sky`).

1. Add a day cycle with **GameObject > AGES > Day Cycle**.
2. Add `Ages Sky Light` to both lights; set the moon's `index` to 1.
3. On the world, turn off **Drive Sun Intensity** and **Drive Moon Intensity**: the sky computes them.
4. Add `EphemSkyBridge` and `EphemSampleControls` next to the world and assign their fields.

The repository's own copy builds the whole scene with **Tools > AGES > Ephem > Build Sample Scene**.
