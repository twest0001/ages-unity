// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Audiograph.EditorTools
{
    [CustomEditor(typeof(AgesAudioGraphSource))]
    [CanEditMultipleObjects]
    internal sealed class AudioGraphSourceInspector : AgesInspector
    {
        AgesSection _parameters;
        StatusChip _chip;
        ProgressBar _level;

        AgesAudioGraphSource Source => (AgesAudioGraphSource)target;

        protected override void BuildHeader(VisualElement header)
        {
            _chip = new StatusChip(AgesStatus.Off, "Stopped");
            header.Add(_chip);
        }

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body, "inputs", "finished", "triggered");
            if (targets.Length > 1) return;

            var transport = new VisualElement();
            transport.AddToClassList("ages-row");
            var play = new Button(() => Source.Play()) { text = "Play" };
            var stop = new Button(() => Source.Stop()) { text = "Stop" };
            transport.Add(play);
            transport.Add(stop);
            _level = new ProgressBar { title = "Level", highValue = 1f };
            _level.AddToClassList("ages-grow");
            transport.Add(_level);
            body.Add(transport);

            _parameters = new AgesSection("Parameters", "ages.audiograph.source.parameters");
            body.Add(_parameters);
            BuildParameters();
            body.Add(Field("finished"));
            body.Add(Field("triggered"));

            body.TrackPropertyValue(serializedObject.FindProperty("graph"), _ => BuildParameters());
            body.schedule.Execute(() =>
            {
                if (target == null) return;
                bool playing = Application.isPlaying;
                play.SetEnabled(playing && Source.isActiveAndEnabled);
                stop.SetEnabled(playing && Source.Voice != null);
                _level.style.display = playing && Source.meters ? DisplayStyle.Flex : DisplayStyle.None;
                if (playing && Source.IsPlaying) _chip.Set(AgesStatus.Ok, "Playing");
                else if (playing && Source.IsFinished) _chip.Set(AgesStatus.Off, "Finished");
                else _chip.Set(AgesStatus.Off, "Stopped");
                if (Source.Voice != null) _level.value = Source.Voice.Peak.Max();
            }).Every(100);
        }

        // One row per graph parameter. Editing a value stores an override and, while playing, applies it.
        void BuildParameters()
        {
            _parameters.Clear();
            var graph = Source.graph;
            if (graph == null)
            {
                _parameters.Add(new Label("Assign a graph to see its parameters."));
                return;
            }
            foreach (var input in graph.Inputs)
            {
                if ((input.flags & AgesAudiographH.AGES_AG_VERTEX_PRIVATE) != 0 ||
                    input.role == AgesAudiographH.AGES_AG_ROLE_AZIMUTH ||
                    input.role == AgesAudiographH.AGES_AG_ROLE_ELEVATION ||
                    input.role == AgesAudiographH.AGES_AG_ROLE_DISTANCE)
                    continue;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var field = ParameterField(input);
                field.AddToClassList("ages-grow");
                row.Add(field);
                if (Source.inputs.Any(o => o.name == input.name))
                {
                    var reset = new Button(() =>
                    {
                        Undo.RecordObject(Source, "Reset parameter");
                        Source.inputs.RemoveAll(o => o.name == input.name);
                        EditorUtility.SetDirty(Source);
                        BuildParameters();
                    }) { text = "↺", tooltip = "Back to the graph's default" };
                    reset.AddToClassList("ages-icon-button");
                    row.Add(reset);
                }
                _parameters.Add(row);
            }
            if (_parameters.childCount == 0) _parameters.Add(new Label("This graph has no parameters."));
        }

        VisualElement ParameterField(GraphVertex input)
        {
            var current = Source.inputs.FirstOrDefault(o => o.name == input.name);
            bool overridden = current.name != null;
            switch (input.type)
            {
                case AgesAudiographH.AGES_AG_TYPE_FLOAT:
                case AgesAudiographH.AGES_AG_TYPE_TIME:
                {
                    bool time = input.type == AgesAudiographH.AGES_AG_TYPE_TIME;
                    float fallback = time
                        ? (float)BitConverter.Int64BitsToDouble(input.defaultBits)
                        : BitConverter.Int32BitsToSingle(unchecked((int)input.defaultBits));
                    var field = new FloatField(input.name) { value = overridden ? current.floatValue : fallback };
                    field.RegisterValueChangedCallback(e => Store(input, o => { o.floatValue = e.newValue; return o; }));
                    return field;
                }
                case AgesAudiographH.AGES_AG_TYPE_INT32:
                {
                    var field = new IntegerField(input.name)
                        { value = overridden ? current.intValue : unchecked((int)input.defaultBits) };
                    field.RegisterValueChangedCallback(e => Store(input, o => { o.intValue = e.newValue; return o; }));
                    return field;
                }
                case AgesAudiographH.AGES_AG_TYPE_BOOL:
                {
                    var field = new Toggle(input.name)
                        { value = overridden ? current.intValue != 0 : input.defaultBits != 0 };
                    field.RegisterValueChangedCallback(e => Store(input, o => { o.intValue = e.newValue ? 1 : 0; return o; }));
                    return field;
                }
                case AgesAudiographH.AGES_AG_TYPE_ENUM:
                {
                    IReadOnlyList<EnumValue> values;
                    try { values = OpCatalog.Current.Enum(input.enumId); }
                    catch (Exception) { values = Array.Empty<EnumValue>(); }
                    if (values.Count == 0) goto default;
                    var names = values.Select(v => v.displayName).ToList();
                    int now = overridden ? current.intValue : unchecked((int)input.defaultBits);
                    int index = Math.Max(0, values.ToList().FindIndex(v => v.value == now));
                    var field = new PopupField<string>(input.name, names, index);
                    field.RegisterValueChangedCallback(e => Store(input, o =>
                    {
                        o.intValue = values[names.IndexOf(e.newValue)].value;
                        return o;
                    }));
                    return field;
                }
                case AgesAudiographH.AGES_AG_TYPE_BUFFER:
                {
                    var field = new ObjectField(input.name)
                        { objectType = typeof(AgesAudioBuffer), value = current.buffer, allowSceneObjects = false };
                    field.RegisterValueChangedCallback(e => Store(input, o => { o.buffer = (AgesAudioBuffer)e.newValue; return o; }));
                    return field;
                }
                case AgesAudiographH.AGES_AG_TYPE_TRIGGER:
                {
                    var fire = new Button(() => Source.Trigger(input.name)) { text = "Fire " + input.name };
                    fire.SetEnabled(Application.isPlaying);
                    return fire;
                }
                default:
                    return new Label($"{input.name} ({GraphCompiler.TypeName(input.type)}): set from script");
            }
        }

        void Store(GraphVertex input, Func<InputOverride, InputOverride> edit)
        {
            Undo.RecordObject(Source, "Change " + input.name);
            int at = Source.inputs.FindIndex(o => o.name == input.name);
            bool added = at < 0;
            var value = edit(added ? new InputOverride { name = input.name } : Source.inputs[at]);
            if (added) Source.inputs.Add(value);
            else Source.inputs[at] = value;
            EditorUtility.SetDirty(Source);
            PrefabUtility.RecordPrefabInstancePropertyModifications(Source);

            var voice = Source.Voice;
            if (voice != null)
                switch (input.type)
                {
                    case AgesAudiographH.AGES_AG_TYPE_FLOAT: voice.SetFloat(input.name, value.floatValue); break;
                    case AgesAudiographH.AGES_AG_TYPE_TIME: voice.SetTime(input.name, value.floatValue); break;
                    case AgesAudiographH.AGES_AG_TYPE_INT32: voice.SetInt(input.name, value.intValue); break;
                    case AgesAudiographH.AGES_AG_TYPE_ENUM: voice.SetEnum(input.name, value.intValue); break;
                    case AgesAudiographH.AGES_AG_TYPE_BOOL: voice.SetBool(input.name, value.intValue != 0); break;
                    case AgesAudiographH.AGES_AG_TYPE_BUFFER: voice.SetBuffer(input.name, value.buffer); break;
                }
            if (added) _parameters.schedule.Execute(BuildParameters); // shows the reset button
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var source = (AgesAudioGraphSource)target;
            if (source.graph == null) yield return AgesIssue.Warning("No graph assigned: the source plays nothing.", source).WithAssignOrCreateAsset<AgesAudioGraph>(source, "graph");
            else if (source.graph.Blob.Length == 0)
                yield return AgesIssue.Error($"{source.graph.name} did not compile: open the Console for the node errors, fix them and re-import the graph.", source.graph);
            else if (source.graph.Channels == 0)
                yield return AgesIssue.Info("This graph makes no sound; it only reports values and triggers.", source);
            if (source.bus != null && source.GetComponent<AudioSource>().spatialBlend > 0f)
                yield return AgesIssue.Info("On a bus the AudioSource's 3D settings do not apply.", source);
        }
    }

    [CustomEditor(typeof(AgesAudioGraphBus))]
    [CanEditMultipleObjects]
    internal sealed class AudioGraphBusInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                if (target != null) stats.Set("Voices", ((AgesAudioGraphBus)target).VoiceCount.ToString());
            }).Every(200);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var bus = (AgesAudioGraphBus)target;
            if (bus.group == null)
                yield return AgesIssue.Error("Assign the mixer group that carries the AGES Graph Bus effect: pick one in Group, or add the effect to a group in the Audio Mixer.", bus).At("group");
            else
                yield return AgesIssue.Info(
                    $"The group '{bus.group.name}' needs the 'AGES Graph Bus' effect with Bus = {bus.bus}.", bus.group);
        }
    }

    [CustomEditor(typeof(AgesAudioGraphWorld))]
    internal sealed class AudioGraphWorldInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                var world = target as AgesAudioGraphWorld;
                if (world == null) return;
                stats.Set("State", world.IsAttached ? "attached" : "not attached");
                stats.Set("Output", $"{world.SampleRate} Hz, {world.OutputChannels} ch, {world.DspFrames} frames");
                stats.Set("Voices", world.Voices.Count.ToString());
                stats.Set("Last swap gap", world.LastSwapUnderrunMs.ToString("0.0") + " ms");
            }).Every(200);
            body.Add(new Button(AudioVoicesWindow.Open) { text = "Open Audio Voices" });
        }
    }

    internal static class AudioGraphMenus
    {
        [MenuItem("GameObject/AGES/Audio Graph/Audio Graph Source", false, 10)]
        static void Source(MenuCommand command) => Create<AgesAudioGraphSource>(command, "Audio Graph Source");

        [MenuItem("GameObject/AGES/Audio Graph/Audio Graph Bus", false, 11)]
        static void Bus(MenuCommand command) => Create<AgesAudioGraphBus>(command, "Audio Graph Bus");

        static void Create<T>(MenuCommand command, string name) where T : Component
        {
            var go = new GameObject(GameObjectUtility.GetUniqueNameForSibling(null, name));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            var added = go.AddComponent<T>();
            if (added is AgesAudioGraphSource) go.GetComponent<AudioSource>().playOnAwake = false;
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeObject = go;
        }
    }
}
