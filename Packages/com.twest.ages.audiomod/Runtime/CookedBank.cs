// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>A bank as the plain arrays of ages_am_bank_desc.</summary>
    public sealed class CookedBank
    {
        public AgesAmParameter[] parameters;
        public AgesAmBus[] buses;
        public uint[] busGenerators;
        public AgesAmGenerator[] generators;
        public AgesAmPatch[] patches;
        public AgesAmPatchInput[] patchInputs;
        public AgesAmMix[] mixes;
        public AgesAmStage[] stages;
        public AgesAmCurveKey[] curveKeys;
        public AgesAmLayer[] layers;
        public AgesAmPaletteEntry[] paletteEntries;
        public AgesAmPalette[] palettes;

        public readonly Dictionary<uint, AmbienceLayer> LayerById = new Dictionary<uint, AmbienceLayer>();
        public readonly List<string> Errors = new List<string>();

        const int CustomCurveSamples = 33;

        public static CookedBank Cook(ModulationBank bank)
        {
            var c = new CookedBank();
            var parameters = new List<ModulationParameter>();
            var buses = new List<ControlBus>();
            var generators = new List<ModulationGenerator>();
            var layers = new List<AmbienceLayer>();

            foreach (var g in bank.generators) Add(generators, g);
            foreach (var b in bank.buses) Add(buses, b);
            foreach (var p in bank.patches)
                if (p != null)
                    foreach (var i in p.inputs) Add(buses, i.bus);
            foreach (var m in bank.mixes)
                if (m != null)
                    foreach (var s in m.stages) Add(buses, s.bus);
            foreach (var b in buses)
            {
                Add(parameters, b.parameter);
                foreach (var g in b.generators) Add(generators, g);
            }
            foreach (var p in bank.patches)
                if (p != null) Add(parameters, p.parameter);
            foreach (var p in bank.palettes)
                if (p != null)
                    foreach (var e in p.entries) Add(layers, e.layer);

            c.parameters = new AgesAmParameter[parameters.Count];
            for (int i = 0; i < parameters.Count; i++)
            {
                var p = parameters[i];
                c.parameters[i] = new AgesAmParameter
                {
                    id = c.Id(p), kind = (int)p.kind,
                    flags = p.clamp ? AgesAudiomodH.AGES_AM_PARAM_FLAG_CLAMP : 0u,
                    default_value = p.defaultValue, unit_min = p.unitMin, unit_max = p.unitMax,
                };
            }

            c.generators = new AgesAmGenerator[generators.Count];
            for (int i = 0; i < generators.Count; i++)
            {
                var g = generators[i];
                uint flags = 0;
                if (g.bypass) flags |= AgesAudiomodH.AGES_AM_GEN_FLAG_BYPASS;
                if (g.loop) flags |= AgesAudiomodH.AGES_AM_GEN_FLAG_LOOP;
                if (g.invert) flags |= AgesAudiomodH.AGES_AM_GEN_FLAG_INVERT;
                c.generators[i] = new AgesAmGenerator
                {
                    id = c.Id(g), kind = (int)g.kind, flags = flags, shape = (int)g.shape,
                    frequency = g.frequency, amplitude = g.amplitude, offset = g.offset, phase = g.phase,
                    pulse_width = g.pulseWidth, exponential_factor = g.exponentialFactor,
                    attack_time = g.attackTime, decay_time = g.decayTime,
                    attack_curve = g.attackCurve, decay_curve = g.decayCurve, gain = g.gain, seed = g.seed,
                };
            }

            var busGenerators = new List<uint>();
            c.buses = new AgesAmBus[buses.Count];
            for (int i = 0; i < buses.Count; i++)
            {
                var b = buses[i];
                uint first = (uint)busGenerators.Count;
                foreach (var g in b.generators)
                    if (g != null) busGenerators.Add((uint)generators.IndexOf(g));
                c.buses[i] = new AgesAmBus
                {
                    id = c.Id(b), parameter = c.ParameterIndex(parameters, b.parameter, b),
                    default_value = b.defaultValue,
                    flags = b.bypass ? AgesAudiomodH.AGES_AM_BUS_FLAG_BYPASS : 0u,
                    first_generator = first, generator_count = (uint)busGenerators.Count - first,
                };
            }
            c.busGenerators = busGenerators.ToArray();

            var patches = new List<AgesAmPatch>();
            var inputs = new List<AgesAmPatchInput>();
            var keys = new List<AgesAmCurveKey>();
            foreach (var p in bank.patches)
            {
                if (p == null) continue;
                uint first = (uint)inputs.Count;
                foreach (var i in p.inputs)
                {
                    if (i.bus == null) { c.Errors.Add($"Patch '{p.name}' has an input without a bus."); continue; }
                    var t = new AgesAmTransform { kind = (int)i.transform, scalar = i.scalar };
                    if (i.transform == TransformCurve.Custom)
                    {
                        t.first_key = (uint)keys.Count;
                        t.key_count = CustomCurveSamples;
                        for (int k = 0; k < CustomCurveSamples; k++)
                        {
                            float x = k / (float)(CustomCurveSamples - 1);
                            keys.Add(new AgesAmCurveKey { time = x, value = i.custom.Evaluate(x) });
                        }
                    }
                    inputs.Add(new AgesAmPatchInput
                    {
                        bus = (uint)buses.IndexOf(i.bus),
                        flags = i.sampleAndHold ? AgesAudiomodH.AGES_AM_INPUT_FLAG_SAMPLE_AND_HOLD : 0u,
                        transform = t,
                    });
                }
                patches.Add(new AgesAmPatch
                {
                    id = c.Id(p), parameter = c.ParameterIndex(parameters, p.parameter, p),
                    flags = p.bypass ? AgesAudiomodH.AGES_AM_PATCH_FLAG_BYPASS : 0u,
                    first_input = first, input_count = (uint)inputs.Count - first,
                });
            }
            c.patches = patches.ToArray();
            c.patchInputs = inputs.ToArray();
            c.curveKeys = keys.ToArray();

            var mixes = new List<AgesAmMix>();
            var stages = new List<AgesAmStage>();
            foreach (var m in bank.mixes)
            {
                if (m == null) continue;
                uint first = (uint)stages.Count;
                foreach (var s in m.stages)
                {
                    if (s.bus == null) { c.Errors.Add($"Mix '{m.name}' has a stage without a bus."); continue; }
                    stages.Add(new AgesAmStage
                    {
                        bus = (uint)buses.IndexOf(s.bus), value = s.value,
                        attack_time = s.attackTime, release_time = s.releaseTime,
                    });
                }
                mixes.Add(new AgesAmMix
                {
                    id = c.Id(m), flags = m.retrigger ? AgesAudiomodH.AGES_AM_MIX_FLAG_RETRIGGER : 0u,
                    first_stage = first, stage_count = (uint)stages.Count - first, duration = m.duration,
                });
            }
            c.mixes = mixes.ToArray();
            c.stages = stages.ToArray();

            c.layers = new AgesAmLayer[layers.Count];
            for (int i = 0; i < layers.Count; i++)
            {
                c.layers[i] = c.CookLayer(layers[i]);
                c.LayerById[c.layers[i].id] = layers[i];
            }
            var entries = new List<AgesAmPaletteEntry>();
            var palettes = new List<AgesAmPalette>();
            foreach (var p in bank.palettes)
            {
                if (p == null) continue;
                uint first = (uint)entries.Count;
                foreach (var e in p.entries)
                {
                    if (e.layer == null) { c.Errors.Add($"Palette '{p.name}' has an empty entry."); continue; }
                    entries.Add(new AgesAmPaletteEntry
                    {
                        layer = (uint)layers.IndexOf(e.layer), volume = e.volume, pitch = e.pitch,
                        fade_in = e.fadeIn, fade_out = e.fadeOut,
                    });
                }
                palettes.Add(new AgesAmPalette { id = c.Id(p), first_entry = first, entry_count = (uint)entries.Count - first });
            }
            c.paletteEntries = entries.ToArray();
            c.palettes = palettes.ToArray();
            c.CheckIds();
            return c;
        }

        static void Add<T>(List<T> list, T item) where T : Object
        {
            if (item != null && !list.Contains(item)) list.Add(item);
        }

        uint Id(Object asset) => ModulationBank.IdOf(asset);

        uint ParameterIndex(List<ModulationParameter> parameters, ModulationParameter p, Object owner)
        {
            int at = parameters.IndexOf(p);
            if (at >= 0) return (uint)at;
            Errors.Add($"'{owner.name}' has no parameter.");
            return uint.MaxValue; // the library rejects the bank
        }

        AgesAmLayer CookLayer(AmbienceLayer l)
        {
            uint f = 0;
            if (l.respawn) f |= AgesAudiomodH.AGES_AM_LAYER_RESPAWN;
            if (l.delayFirstSpawn) f |= AgesAudiomodH.AGES_AM_LAYER_DELAY_FIRST;
            if (l.cullByDistance) f |= AgesAudiomodH.AGES_AM_LAYER_CULL_DISTANCE;
            if (l.cullIgnoresHeight) f |= AgesAudiomodH.AGES_AM_LAYER_CULL_IGNORE_HEIGHT;
            if (l.clampHeight) f |= AgesAudiomodH.AGES_AM_LAYER_CLAMP_HEIGHT;
            if (l.heightRelativeToListener) f |= AgesAudiomodH.AGES_AM_LAYER_HEIGHT_RELATIVE;
            if (l.randomVolume) f |= AgesAudiomodH.AGES_AM_LAYER_RANDOM_VOLUME;
            if (l.randomPitch) f |= AgesAudiomodH.AGES_AM_LAYER_RANDOM_PITCH;
            if (l.fade) f |= AgesAudiomodH.AGES_AM_LAYER_FADE;
            if (l.fadeInOnRetriggerOnly) f |= AgesAudiomodH.AGES_AM_LAYER_FADE_IN_RETRIGGER_ONLY;
            if (l.randomSeek) f |= AgesAudiomodH.AGES_AM_LAYER_RANDOM_SEEK;
            if (l.limitDuration) f |= AgesAudiomodH.AGES_AM_LAYER_LIMIT_DURATION;
            if (l.rotate) f |= AgesAudiomodH.AGES_AM_LAYER_ROTATE;
            if (l.placeByTrace) f |= AgesAudiomodH.AGES_AM_LAYER_BY_TRACE;
            if (l.filterByPoints) f |= AgesAudiomodH.AGES_AM_LAYER_FILTER_POINTS;
            if (l.clip == null) Errors.Add($"Layer '{l.name}' has no clip.");
            return new AgesAmLayer
            {
                id = Id(l), sound_id = ModulationBank.IdOf(l.clip), flags = f, max_voices = l.maxVoices,
                sound_duration = l.clip == null || l.loopClip ? 0f : l.clip.length,
                volume_base = l.volume, pitch_base = l.pitch,
                volume_min = l.volumeRange.x, volume_max = l.volumeRange.y,
                pitch_min = l.pitchRange.x, pitch_max = l.pitchRange.y,
                fade_in_min = l.fadeIn.x, fade_in_max = l.fadeIn.y,
                fade_out_min = l.fadeOut.x, fade_out_max = l.fadeOut.y,
                first_delay_min = l.firstDelay.x, first_delay_max = l.firstDelay.y,
                spawn_delay_min = l.spawnDelay.x, spawn_delay_max = l.spawnDelay.y,
                distance_min = l.distance.x, distance_max = l.distance.y,
                angle_min = l.angle.x * Mathf.Deg2Rad, angle_max = l.angle.y * Mathf.Deg2Rad,
                height_min = l.height.x, height_max = l.height.y,
                duration_min = l.duration.x, duration_max = l.duration.y,
                azimuth_min = l.azimuth.x * Mathf.Deg2Rad, azimuth_max = l.azimuth.y * Mathf.Deg2Rad,
                altitude_min = l.altitude.x * Mathf.Deg2Rad, altitude_max = l.altitude.y * Mathf.Deg2Rad,
                trace_distance = l.traceDistance,
                trace_vector = new AgesVec3 { x = l.traceVector.x, y = l.traceVector.y, z = l.traceVector.z },
                point_tag = string.IsNullOrEmpty(l.pointTag) ? 0u : AgesCore.NameId(l.pointTag),
                min_points = (uint)Mathf.Max(0, l.minPoints), point_radius = l.pointRadius,
            };
        }

        void CheckIds()
        {
            Check("parameter", parameters, p => p.id);
            Check("bus", buses, b => b.id);
            Check("generator", generators, g => g.id);
            Check("patch", patches, p => p.id);
            Check("mix", mixes, m => m.id);
            Check("layer", layers, l => l.id);
            Check("palette", palettes, p => p.id);
        }

        void Check<T>(string what, T[] items, System.Func<T, uint> id)
        {
            var seen = new HashSet<uint>();
            foreach (var item in items)
                if (!seen.Add(id(item)))
                    Errors.Add($"Two {what} assets have names with the same id {id(item):x8}; rename one.");
        }

        /// <summary>Calls bank_register on the given table (the live one, or a new image during a swap).</summary>
        public unsafe int Register(void* ctx, AgesAmApi* api, uint bankId)
        {
            fixed (AgesAmParameter* p0 = parameters)
            fixed (AgesAmBus* p1 = buses)
            fixed (uint* p2 = busGenerators)
            fixed (AgesAmGenerator* p3 = generators)
            fixed (AgesAmPatch* p4 = patches)
            fixed (AgesAmPatchInput* p5 = patchInputs)
            fixed (AgesAmMix* p6 = mixes)
            fixed (AgesAmStage* p7 = stages)
            fixed (AgesAmCurveKey* p8 = curveKeys)
            fixed (AgesAmLayer* p9 = layers)
            fixed (AgesAmPaletteEntry* p10 = paletteEntries)
            fixed (AgesAmPalette* p11 = palettes)
            {
                var desc = new AgesAmBankDesc
                {
                    size = (uint)sizeof(AgesAmBankDesc), version = 1,
                    parameters = p0, buses = p1, bus_generators = p2, generators = p3, patches = p4,
                    patch_inputs = p5, mixes = p6, stages = p7, curve_keys = p8, layers = p9,
                    palette_entries = p10, palettes = p11,
                    parameter_count = (uint)parameters.Length, bus_count = (uint)buses.Length,
                    bus_generator_count = (uint)busGenerators.Length, generator_count = (uint)generators.Length,
                    patch_count = (uint)patches.Length, patch_input_count = (uint)patchInputs.Length,
                    mix_count = (uint)mixes.Length, stage_count = (uint)stages.Length,
                    curve_key_count = (uint)curveKeys.Length, layer_count = (uint)layers.Length,
                    palette_entry_count = (uint)paletteEntries.Length, palette_count = (uint)palettes.Length,
                };
                return api->bank_register(ctx, bankId, &desc);
            }
        }
    }
}
