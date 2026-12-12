// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEngine;

namespace Ages.AudioMod.EditorTools
{
    [CustomEditor(typeof(ModulationBank))]
    internal sealed class ModulationBankInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var cooked = CookedBank.Cook((ModulationBank)target);
            foreach (var error in cooked.Errors) yield return AgesIssue.Error(error, target);
            yield return AgesIssue.Info(
                $"{cooked.buses.Length} buses, {cooked.mixes.Length} mixes, {cooked.patches.Length} patches, " +
                $"{cooked.generators.Length} generators, {cooked.layers.Length} layers", target);
        }
    }

    [CustomEditor(typeof(ControlBus))]
    internal sealed class ControlBusInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (((ControlBus)target).parameter == null) yield return AgesIssue.Error("The bus has no parameter: choose the Parameter this bus controls.", target).At("parameter");
        }
    }

    [CustomEditor(typeof(ModulationPatch))]
    internal sealed class ModulationPatchInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var patch = (ModulationPatch)target;
            if (patch.parameter == null) yield return AgesIssue.Error("The patch has no parameter: choose the Parameter this patch drives.", target).At("parameter");
            if (patch.inputs.Count > AgesAudiomodH.AGES_AM_MAX_PATCH_INPUTS)
                yield return AgesIssue.Error($"At most {AgesAudiomodH.AGES_AM_MAX_PATCH_INPUTS} inputs.", target)
                    .WithFix($"Keep the first {AgesAudiomodH.AGES_AM_MAX_PATCH_INPUTS}", () => AgesUndo.Modify(target, "Trim patch inputs",
                        () => patch.inputs.RemoveRange((int)AgesAudiomodH.AGES_AM_MAX_PATCH_INPUTS, patch.inputs.Count - (int)AgesAudiomodH.AGES_AM_MAX_PATCH_INPUTS)));
            foreach (var input in patch.inputs)
                if (input.bus == null) yield return AgesIssue.Error("An input has no bus: choose a Control Bus in it or remove the input.", target)
                    .WithFix("Remove inputs without a bus", () => AgesUndo.Modify(target, "Remove empty inputs", () => patch.inputs.RemoveAll(i => i.bus == null)));
                else if (patch.parameter != null && input.bus.parameter != null && input.bus.parameter.kind != patch.parameter.kind)
                    yield return AgesIssue.Warning($"Bus '{input.bus.name}' is a different kind of parameter than the patch: use a bus of the same kind or change the patch parameter.", input.bus);
        }
    }

    [CustomEditor(typeof(BusMix))]
    internal sealed class BusMixInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var mix = (BusMix)target;
            if (mix.stages.Count == 0) yield return AgesIssue.Warning("A mix without stages does nothing: add a stage with a Control Bus.", target);
            foreach (var stage in mix.stages)
                if (stage.bus == null) yield return AgesIssue.Error("A stage has no bus: choose a Control Bus in it or remove the stage.", target)
                    .WithFix("Remove stages without a bus", () => AgesUndo.Modify(target, "Remove empty stages", () => mix.stages.RemoveAll(s => s.bus == null)));
                else if (stage.attackTime <= 0f) yield return AgesIssue.Info($"'{stage.bus.name}' jumps (zero attack).", target);
        }
    }

    [CustomEditor(typeof(AmbiencePalette))]
    internal sealed class AmbiencePaletteInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var palette = (AmbiencePalette)target;
            if (palette.entries.Count == 0) yield return AgesIssue.Warning("The palette is empty: add an entry with an ambience layer.", target);
            foreach (var entry in palette.entries)
                if (entry.layer == null) yield return AgesIssue.Error("An entry has no layer: choose a layer in it or remove the entry.", target)
                    .WithFix("Remove entries without a layer", () => AgesUndo.Modify(target, "Remove empty entries", () => palette.entries.RemoveAll(e => e.layer == null)));
                else if (entry.layer.clip == null) yield return AgesIssue.Error($"Layer '{entry.layer.name}' has no clip: open the layer and assign an Audio Clip.", entry.layer);
        }
    }

    /// <summary>Inspector and Scene view handles of an audio zone.</summary>
    [CustomEditor(typeof(AudioZone))]
    internal sealed class AudioZoneInspector : AgesInspector
    {
        readonly BoxBoundsHandle _box = new BoxBoundsHandle();
        readonly SphereBoundsHandle _sphere = new SphereBoundsHandle();
        readonly CapsuleBoundsHandle _capsule = new CapsuleBoundsHandle();

        void OnSceneGUI()
        {
            var zone = (AudioZone)target;
            var t = zone.transform;
            var scale = t.lossyScale;
            var half = Vector3.Scale(zone.halfExtents,
                new Vector3(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z)));
            using (new Handles.DrawingScope(Color.cyan, Matrix4x4.TRS(t.position, t.rotation, Vector3.one)))
            {
                EditorGUI.BeginChangeCheck();
                Vector3 next = half;
                switch (zone.shape)
                {
                    case ZoneShape.Sphere:
                        _sphere.center = Vector3.zero;
                        _sphere.radius = half.x;
                        _sphere.DrawHandle();
                        next.x = _sphere.radius;
                        break;
                    case ZoneShape.Box:
                        _box.center = Vector3.zero;
                        _box.size = half * 2f;
                        _box.DrawHandle();
                        next = _box.size * 0.5f;
                        break;
                    default:
                        _capsule.center = Vector3.zero;
                        _capsule.radius = half.x;
                        _capsule.height = half.y * 2f;
                        _capsule.DrawHandle();
                        next = new Vector3(_capsule.radius, _capsule.height * 0.5f, half.z);
                        break;
                }
                if (!EditorGUI.EndChangeCheck()) return;
                Undo.RecordObject(zone, "Resize audio zone");
                zone.halfExtents = new Vector3(
                    next.x / Mathf.Max(Mathf.Abs(scale.x), 1e-4f),
                    next.y / Mathf.Max(Mathf.Abs(scale.y), 1e-4f),
                    next.z / Mathf.Max(Mathf.Abs(scale.z), 1e-4f));
                EditorUtility.SetDirty(zone);
            }
        }
    }

    internal static class AudioModMenus
    {
        [MenuItem("GameObject/AGES/Audio Modulation/Audio Modulation World", false, 10)]
        static void World(MenuCommand command) => Create<AudioModWorld>(command, "Audio Modulation World");

        [MenuItem("GameObject/AGES/Audio Modulation/Audio Zone", false, 10)]
        static void Zone(MenuCommand command) => Create<AudioZone>(command, "Audio Zone");

        static void Create<T>(MenuCommand command, string name) where T : Component
        {
            var go = new GameObject(name, typeof(T));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeObject = go;
        }
    }

    // The AGES header and the default fields, for the types without checks of their own.
    [CustomEditor(typeof(AmbienceLayer))]
    internal sealed class AmbienceLayerInspector : AgesInspector { }

    [CustomEditor(typeof(AmbiencePlayer))]
    internal sealed class AmbiencePlayerInspector : AgesInspector { }

    [CustomEditor(typeof(AudioAnalysisAsset))]
    internal sealed class AudioAnalysisAssetInspector : AgesInspector { }

    [CustomEditor(typeof(AudioAnalyzerTap))]
    internal sealed class AudioAnalyzerTapInspector : AgesInspector { }

    [CustomEditor(typeof(AudioModWorld))]
    internal sealed class AudioModWorldInspector : AgesInspector { }

    [CustomEditor(typeof(ModulationDestination))]
    internal sealed class ModulationDestinationInspector : AgesInspector { }

    [CustomEditor(typeof(ModulationGenerator))]
    internal sealed class ModulationGeneratorInspector : AgesInspector { }

    [CustomEditor(typeof(ModulationParameter))]
    internal sealed class ModulationParameterInspector : AgesInspector { }

    [CustomEditor(typeof(MotorModel))]
    internal sealed class MotorModelInspector : AgesInspector { }

    [CustomEditor(typeof(MotorSound))]
    internal sealed class MotorSoundInspector : AgesInspector { }

    [CustomEditor(typeof(WaveTableAsset))]
    internal sealed class WaveTableAssetInspector : AgesInspector { }

    [CustomEditor(typeof(WaveTablePlayer))]
    internal sealed class WaveTablePlayerInspector : AgesInspector { }

    [CustomEditor(typeof(ZoneAffectedSource))]
    internal sealed class ZoneAffectedSourceInspector : AgesInspector { }

#if AGES_AUDIOGRAPH
    [CustomEditor(typeof(ModulationToGraphInput))]
    internal sealed class ModulationToGraphInputInspector : AgesInspector { }
#endif
}
