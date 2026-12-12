// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Audiograph.EditorTools;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Audio;

namespace Ages.Audiograph.Sample
{
    /// <summary>
    /// Writes the sample's graphs (through the Graph Toolkit API, so they open in
    /// the editor), its mixer with the AGES Graph Bus effect, and its scene.
    ///   -executeMethod Ages.Audiograph.Sample.BuildAudioGraphSample.Run
    /// </summary>
    public static class BuildAudioGraphSample
    {
        const string Folder = "Assets/AgesSamples/AudioGraph/Sample/Content";
        public const string Scene = Folder + "/AudioGraphSample.unity";

        public static void Run()
        {
            try
            {
                Build();
                Debug.Log("AGES-PASS audiograph sample built | " + Scene);
                if (Application.isBatchMode) EditorApplication.Exit(0);
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL audiograph sample | " + e);
                if (Application.isBatchMode) EditorApplication.Exit(1);
            }
        }

        internal static void Build()
        {
            Directory.CreateDirectory(Folder);
            AssetDatabase.Refresh();

            var click = AssetDatabase.LoadAssetAtPath<AgesAudioBuffer>(Folder + "/Click.asset");
            if (click == null)
            {
                click = ScriptableObject.CreateInstance<AgesAudioBuffer>();
                AssetDatabase.CreateAsset(click, Folder + "/Click.asset");
            }
            _ = click.Id; // writes the GUID id into the asset
            AssetDatabase.SaveAssets();

            var pad = Pad(Folder + "/SynthPad.agesaudiograph");
            var step = Footstep(Folder + "/Footstep.agesaudiograph", click);
            var drone = Drone(Folder + "/Drone.agesaudiograph");
            var group = Mixer(Folder + "/AudioGraphSample.mixer");
            BuildScene(pad, step, drone, click, group);
        }

        // ---- graph authoring ------------------------------------------------

        static AgesAudioGraph Author(string path, Action<AudioGraphAsset> author)
        {
            AssetDatabase.DeleteAsset(path);
            var graph = GraphDatabase.CreateGraph<AudioGraphAsset>(path);
            graph.UndoBeginRecordGraph("Build sample graph");
            author(graph);
            graph.UndoEndRecordGraph();
            GraphDatabase.SaveGraph(graph);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            var asset = AssetDatabase.LoadAssetAtPath<AgesAudioGraph>(path);
            if (asset == null || asset.Blob.Length == 0)
                throw new InvalidOperationException(path + " did not compile; see the import errors");
            return asset;
        }

        static OpNode Op(AudioGraphAsset graph, string name, float x, float y)
        {
            var node = typeof(OpNode).Assembly.GetTypes()
                .Where(t => t.IsSubclassOf(typeof(OpNode)) && !t.IsAbstract)
                .Select(t => (OpNode)Activator.CreateInstance(t))
                .First(n => n.OpName == name);
            node.Position = new Vector2(x, y);
            graph.AddNode(node);
            return node;
        }

        static IPort In(INode node, string vertex) => node.GetInputPortByName(OpNode.InputPrefix + vertex);
        static IPort Out(INode node, string vertex) => node.GetOutputPortByName(OpNode.OutputPrefix + vertex);

        static void Set<T>(INode node, string vertex, T value)
        {
            if (!In(node, vertex).TrySetValue(value))
                throw new InvalidOperationException($"cannot set '{vertex}'");
        }

        static void Wire(AudioGraphAsset graph, IPort from, IPort to)
        {
            if (from == null || to == null) throw new InvalidOperationException("a port is missing");
            graph.Connect(from, to);
        }

        static IPort Read(AudioGraphAsset graph, IVariable variable, float x, float y) =>
            graph.AddVariableNode(variable, new Vector2(x, y)).GetOutputPorts().First();

        static AudioOutputNode Output(AudioGraphAsset graph, float x, float y, AudioOutputNode.Channels layout)
        {
            var node = new AudioOutputNode { Position = new Vector2(x, y) };
            graph.AddNode(node);
            if (!node.GetNodeOptionByName("layout").TrySetValue(layout))
                throw new InvalidOperationException("cannot set the output layout");
            return node;
        }

        static IPort Channel(AudioOutputNode node, int i) => node.GetInputPortByName(AudioOutputNode.ChannelPort(i));

        // Saw and a sine an octave down, shaped by an envelope, filtered, into the plate.
        static AgesAudioGraph Pad(string path) => Author(path, g =>
        {
            var note = g.CreateVariable("Note", 220f, VariableKind.Input);
            var cutoff = g.CreateVariable("Cutoff", 1200f, VariableKind.Input);
            var press = g.CreateVariable("Press", typeof(TriggerSignal), null, VariableKind.Input);
            var release = g.CreateVariable("Release", typeof(TriggerSignal), null, VariableKind.Input);

            var octave = Op(g, "ages.math.mul.float", -700, 200);
            Wire(g, Read(g, note, -900, 200), In(octave, "PrimaryOperand"));
            Set(octave, "AdditionalOperands", 0.5f);

            var saw = Op(g, "ages.osc.saw.audio", -450, 0);
            Wire(g, Read(g, note, -900, 0), In(saw, "Frequency"));
            var sine = Op(g, "ages.osc.sine.audio", -450, 220);
            Wire(g, Out(octave, "Out"), In(sine, "Frequency"));

            var mix = Op(g, "ages.mix.mixer.mono.2", -150, 60);
            Wire(g, Out(saw, "Audio"), In(mix, "In 0"));
            Wire(g, Out(sine, "Audio"), In(mix, "In 1"));
            Set(mix, "Gain 0", 0.3f);
            Set(mix, "Gain 1", 0.4f);

            var envelope = Op(g, "ages.env.adsr.audio", -150, 300);
            Wire(g, Read(g, press, -450, 360), In(envelope, "Trigger Attack"));
            Wire(g, Read(g, release, -450, 440), In(envelope, "Trigger Release"));
            Set(envelope, "Attack Time", 0.35);
            Set(envelope, "Decay Time", 0.6);
            Set(envelope, "Sustain Level", 0.7f);
            Set(envelope, "Release Time", 1.4);

            var shaped = Op(g, "ages.math.mul.audio", 150, 100);
            Wire(g, Out(mix, "Out"), In(shaped, "PrimaryOperand"));
            Wire(g, Out(envelope, "Out Envelope"), In(shaped, "AdditionalOperands"));

            var filter = Op(g, "ages.filter.biquad", 420, 100);
            Wire(g, Out(shaped, "Out"), In(filter, "In"));
            Wire(g, Read(g, cutoff, 150, 300), In(filter, "Cutoff Frequency"));

            var plate = Op(g, "ages.reverb.plate", 700, 100);
            Wire(g, Out(filter, "Out"), In(plate, "In Left"));
            Wire(g, Out(filter, "Out"), In(plate, "In Right"));
            Set(plate, "Wet Level", 0.35f);

            var output = Output(g, 1000, 100, AudioOutputNode.Channels.Stereo);
            Wire(g, Out(plate, "Out Left"), Channel(output, 0));
            Wire(g, Out(plate, "Out Right"), Channel(output, 1));
        });

        // One step: a random pitch, then the click; the voice finishes with the wave.
        static AgesAudioGraph Footstep(string path, AgesAudioBuffer click) => Author(path, g =>
        {
            var wave = g.CreateVariable("Click", click, VariableKind.Input);
            var onPlay = new OnPlayNode { Position = new Vector2(-600, 0) };
            g.AddNode(onPlay);

            var pitch = Op(g, "ages.random.get.float", -350, 0);
            Wire(g, onPlay.GetOutputPortByName(OnPlayNode.Port), In(pitch, "Next"));
            Set(pitch, "Min", -4f);
            Set(pitch, "Max", 4f);

            var player = Op(g, "ages.wave.player.mono", 0, 0);
            Wire(g, Out(pitch, "On Next"), In(player, "Play"));
            Wire(g, Read(g, wave, -350, 250), In(player, "Wave Asset"));
            Wire(g, Out(pitch, "Value"), In(player, "Pitch Shift"));

            var output = Output(g, 350, 0, AudioOutputNode.Channels.Mono);
            Wire(g, Out(player, "Out Mono"), Channel(output, 0));
            var finished = new OnFinishedNode { Position = new Vector2(350, 200) };
            g.AddNode(finished);
            Wire(g, Out(player, "On Finished"), finished.GetInputPortByName(OnFinishedNode.Port));
        });

        // A quiet saw behind a slowly moving filter; sixty-four of these make a chord cluster.
        static AgesAudioGraph Drone(string path) => Author(path, g =>
        {
            var pitch = g.CreateVariable("Pitch", 55f, VariableKind.Input);

            var lfo = Op(g, "ages.osc.lfo", -300, 220);
            Set(lfo, "Frequency", 0.13f);
            Set(lfo, "Min Value", 180f);
            Set(lfo, "Max Value", 900f);

            var saw = Op(g, "ages.osc.saw.audio", -300, 0);
            Wire(g, Read(g, pitch, -600, 0), In(saw, "Frequency"));

            var filter = Op(g, "ages.filter.biquad", 0, 0);
            Wire(g, Out(saw, "Audio"), In(filter, "In"));
            Wire(g, Out(lfo, "Out"), In(filter, "Cutoff Frequency"));

            var level = Op(g, "ages.math.mul.audio_float", 300, 0);
            Wire(g, Out(filter, "Out"), In(level, "PrimaryOperand"));
            Set(level, "AdditionalOperands", 0.005f); // 64 in phase still leave headroom

            var output = Output(g, 600, 0, AudioOutputNode.Channels.Mono);
            Wire(g, Out(level, "Out"), Channel(output, 0));
        });

        // ---- mixer ------------------------------------------------------------

        // There is no public API for building a mixer; these are the editor's own calls.
        static AudioMixerGroup Mixer(string path)
        {
            var existing = AssetDatabase.LoadAssetAtPath<AudioMixer>(path);
            if (existing != null) return existing.FindMatchingGroups("Drones").First();

            var editor = typeof(UnityEditor.Editor).Assembly;
            var controllerType = editor.GetType("UnityEditor.Audio.AudioMixerController", true);
            var groupType = editor.GetType("UnityEditor.Audio.AudioMixerGroupController", true);
            var effectType = editor.GetType("UnityEditor.Audio.AudioMixerEffectController", true);
            const BindingFlags all = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public |
                                     BindingFlags.NonPublic;

            var mixer = controllerType.GetMethod("CreateMixerControllerAtPath", all).Invoke(null, new object[] { path });
            var master = controllerType.GetProperty("masterGroup", all).GetValue(mixer);
            var group = controllerType.GetMethod("CreateNewGroup", all).Invoke(mixer, new object[] { "Drones", false });
            controllerType.GetMethod("AddChildToParent", all).Invoke(mixer, new[] { group, master });
            // A new mixer may have no view yet; the Audio Mixer window makes one and shows every group.
            if (((Array)controllerType.GetProperty("views", all).GetValue(mixer)).Length > 0)
                controllerType.GetMethod("AddGroupToCurrentView", all).Invoke(mixer, new[] { group });

            var effect = Activator.CreateInstance(effectType, all, null, new object[] { "AGES Graph Bus" }, null);
            controllerType.GetMethod("AddNewSubAsset", all).Invoke(mixer, new[] { effect, (object)false });
            effectType.GetMethod("PreallocateGUIDs", all).Invoke(effect, null);
            int at = ((Array)groupType.GetProperty("effects", all).GetValue(group)).Length;
            groupType.GetMethod("InsertEffect", all).Invoke(group, new[] { effect, at });

            // Voices come from the effect, not from sources, so the mixer must not suspend.
            var serialized = new SerializedObject((UnityEngine.Object)mixer);
            var suspend = serialized.FindProperty("m_EnableSuspend");
            if (suspend != null) suspend.boolValue = false;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            EditorUtility.SetDirty((UnityEngine.Object)mixer);
            AssetDatabase.SaveAssets();
            return ((AudioMixer)mixer).FindMatchingGroups("Drones").First();
        }

        // ---- scene ------------------------------------------------------------

        static void BuildScene(AgesAudioGraph pad, AgesAudioGraph step, AgesAudioGraph drone, AgesAudioBuffer click,
                               AudioMixerGroup group)
        {
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            var camera = new GameObject("Camera", typeof(Camera), typeof(AudioListener));
            camera.GetComponent<Camera>().clearFlags = CameraClearFlags.SolidColor;
            camera.GetComponent<Camera>().backgroundColor = new Color(0.12f, 0.13f, 0.15f);

            var bus = new GameObject("Drone Bus").AddComponent<AgesAudioGraphBus>();
            bus.group = group;
            bus.meters = true;

            var padObject = new GameObject("Synth Pad");
            padObject.AddComponent<AudioSource>().playOnAwake = false;
            var padSource = padObject.AddComponent<AgesAudioGraphSource>();
            padSource.graph = pad;
            padSource.meters = true;

            var controller = new GameObject("Sample").AddComponent<AudioGraphSampleController>();
            controller.pad = padSource;
            controller.footstep = step;
            controller.drone = drone;
            controller.click = click;
            controller.bus = bus;

            EditorSceneManager.SaveScene(scene, Scene);
        }
    }
}
