// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.AudioMod.Editor
{
    /// <summary>
    /// Batch check: -executeMethod Ages.AudioMod.Editor.Validation.Run. Prints
    /// AGES-PASS / AGES-FAIL lines. Motor, analysis and swap checks are not written yet.
    /// </summary>
    public static unsafe class Validation
    {
        /// <summary>Runs the checks without leaving the editor; returns the number that failed.</summary>
        public static int Check()
        {
            int failures = 0;
            failures += Step("layouts", Layouts);
            failures += Step("mix fade and zone crossing", MixAndZone);
            Debug.Log(failures == 0 ? "AGES-PASS audiomod package" : $"AGES-FAIL audiomod package | {failures} failed");
            return failures;
        }

        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        static int Step(string name, Func<string> check)
        {
            try
            {
                Debug.Log($"AGES-PASS audiomod {name} | {check()}");
                return 0;
            }
            catch (Exception e)
            {
                Debug.Log($"AGES-FAIL audiomod {name} | {e.Message}");
                return 1;
            }
        }

        static void Expect(bool condition, string what)
        {
            if (!condition) throw new InvalidOperationException(what);
        }

        static string Layouts()
        {
            string output = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check",
                SystemPaths.ProjectRoot, out int code);
            var layout = BindingLayoutCheck.Check();
            Expect(code == 0, output.Trim().Replace("\n", "; "));
            Expect(layout.Problems.Count == 0 && layout.Structs > 0, string.Join("; ", layout.Problems));
            return $"{layout.Structs} structs, {layout.Fields} fields";
        }

        static string MixAndZone()
        {
            var parameter = ScriptableObject.CreateInstance<ModulationParameter>();
            parameter.name = "validate.volume";
            var bus = ScriptableObject.CreateInstance<ControlBus>();
            bus.name = "validate.bus";
            bus.parameter = parameter;
            var mix = ScriptableObject.CreateInstance<BusMix>();
            mix.name = "validate.mix";
            mix.stages.Add(new MixStage { bus = bus, value = 0f, attackTime = 1f, releaseTime = 1f });
            var bank = ScriptableObject.CreateInstance<ModulationBank>();
            bank.name = "validate.bank";
            bank.mixes.Add(mix);

            var system = AudioModSystem.Open();
            AudioModBanks.Acquire(bank);
            var world = default(AgesAmWorld);
            try
            {
                var desc = new AgesAmWorldDesc
                {
                    size = (uint)sizeof(AgesAmWorldDesc), version = 1, bank_id = ModulationBank.IdOf(bank), seed = 1,
                };
                AgesCore.Check(system.Api.world_create(system.Context, &desc, &world), "world_create");
                AgesCore.Check(system.Api.mix_activate(system.Context, world, ModulationBank.IdOf(mix)), "mix_activate");
                float half = Step(system, world, ModulationBank.IdOf(bus));
                float full = Step(system, world, ModulationBank.IdOf(bus));
                Expect(Mathf.Abs(half - 0.5f) < 1e-4f && Mathf.Abs(full) < 1e-4f, $"fade read {half}, {full}");

                var zone = new AgesAmZone
                {
                    size = (uint)sizeof(AgesAmZone), version = 1, id = 1, flags = AgesAudiomodH.AGES_AM_ZONE_FLAG_ENABLED,
                    payload = AgesAudiomodH.AGES_AM_ZONE_VOLUME, shape = AgesAudiomodH.AGES_AM_SHAPE_BOX,
                    rotation = new AgesQuat { w = 1f }, half_extents = new AgesVec3 { x = 5f, y = 5f, z = 5f },
                    exterior_volume = 0.2f, interior_volume = 1f,
                    exterior_lpf = 20000f, interior_lpf = 20000f,
                };
                AgesCore.Check(system.Api.zone_set(system.Context, world, &zone), "zone_set");
                AgesVec3 inside = default;
                AgesAmListenerState state;
                AgesCore.Check(system.Api.listener_update(system.Context, world, &inside, 0.1, &state), "listener_update");
                Expect(state.inside_count == 1, $"inside_count {state.inside_count}");
                var outside = new AgesVec3 { x = 20f };
                var source = default(AgesAmSourceState);
                AgesCore.Check(system.Api.zones_sources(system.Context, world, &outside, &source, 0, 1), "zones_sources");
                Expect(Mathf.Abs(source.gain - 0.2f) < 1e-4f, $"gain outside the zone {source.gain}");
                return "fade 0.5 then 0, outside gain 0.2";
            }
            finally
            {
                if (world.id != 0) system.Api.world_destroy(system.Context, world);
                AudioModBanks.Release(bank);
                foreach (var o in new UnityEngine.Object[] { bank, mix, bus, parameter }) UnityEngine.Object.DestroyImmediate(o);
            }
        }

        static float Step(SystemHandle<AgesAmApi> system, AgesAmWorld world, uint bus)
        {
            AgesCore.Check(system.Api.world_update(system.Context, world, 0.5), "world_update");
            var reference = new AgesAmValueRef { kind = AgesAudiomodH.AGES_AM_VALUE_BUS, id = bus };
            AgesAmValue value;
            AgesCore.Check(system.Api.values_read(system.Context, world, &reference, 1, &value), "values_read");
            return value.normalized;
        }
    }
}
