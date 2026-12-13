# Face rig test data

`rl_unit_behavior_test.dna` is RigLogic's own behaviour unit-test file, copied unchanged from
Unreal Engine 5.9.0 (`Engine/Plugins/Animation/RigLogic/Content/Test/DNA/rl_unit_behavior_test.dna`).
It is Licensed Technology under the Unreal Engine EULA only (see `LICENSE-UnrealEngine-EULA.md`),
not covered by the AGES licence. Copyright Epic Games, Inc. All Rights Reserved.

`sample_v21.dna` and `sample_v28.dna` are a tiny made-up rig (three bones, two blend shapes,
one wrinkle map, one quad mesh) written by the native test writer
(`native/systems/facerig/tests/dna_writer.hpp`, `DnaRig::sample()` with `CTRL_expressions.*`
raw control names) in the 2.1 and 2.8 layouts.

Full DNA face rig files are not kept in git. The tests also read `~/ages-test-data/dna/*.dna`
(or `$AGES_DNA_SAMPLES`) and its `local-only/` folder when they exist, and skip those cases otherwise.
