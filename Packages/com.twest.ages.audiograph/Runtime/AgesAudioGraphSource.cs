// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.IntegerTime;
using UnityEngine;
using UnityEngine.Audio;
using UnityEngine.Events;
using static UnityEngine.Audio.ProcessorInstance;

namespace Ages.Audiograph
{
    /// <summary>A value set on a graph input before the voice's first block.</summary>
    [Serializable]
    public struct InputOverride
    {
        [Tooltip("Name of the graph input this value is applied to.")]
        public string name;
        [Tooltip("float and time inputs")]
        public float floatValue;   // float and time inputs
        public int intValue;       // int, enum and bool (0/1) inputs
        [Tooltip("Audio buffer assigned to the input, for inputs that take a sample.")]
        public AgesAudioBuffer buffer;
    }

    /// <summary>
    /// Plays an audio graph. As its own source it is the AudioSource's generator,
    /// so Unity applies volume, 3D panning, rolloff and mixer routing; on a bus it
    /// renders inside that group's "AGES Graph Bus" effect.
    /// </summary>
    [AddComponentMenu("AGES/Audio Graph/Audio Graph Source")]
    [RequireComponent(typeof(AudioSource))]
    [DefaultExecutionOrder(-200)]
    [Icon("Packages/com.twest.ages.audiograph/Editor/Icons/AudioSource.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/audiograph/DESIGN.md")]
    public sealed unsafe class AgesAudioGraphSource : MonoBehaviour, IAudioGenerator
    {
        [Tooltip("The graph to play.")]
        public AgesAudioGraph graph;

        [Tooltip("Start when the component is enabled.")]
        public bool playOnEnable = true;

        [Tooltip("Mix on a bus instead of through this AudioSource. 3D settings of the source then do not apply.")]
        public AgesAudioGraphBus bus;

        [Tooltip("Report peak and RMS per channel (live meters).")]
        public bool meters;

        [Tooltip("Random seed for graphs that use the instance seed; 0 = a different one each time.")]
        public long seed;

        [Tooltip("Values set on graph inputs before the first block plays.")]
        public List<InputOverride> inputs = new List<InputOverride>();

        [Tooltip("Raised when the graph finishes playing.")]
        public UnityEvent finished = new UnityEvent();
        [Tooltip("Raised when the graph fires a named trigger; passes the trigger name.")]
        public UnityEvent<string> triggered = new UnityEvent<string>();

        /// <summary>(output name, value) of watched graph outputs.</summary>
        public event Action<string, AgesValue> OnValue;

        AudioSource _audio;
        AgesAudioGraphWorld _world;
        float _gain = 1f;

        public AgesVoice Voice { get; private set; }
        public bool IsPlaying => Voice != null && Voice.IsAlive && !Voice.IsFinished;
        public ulong FramesRendered => Voice != null ? Voice.FramesRendered : 0;
        public bool IsFinished => Voice != null && Voice.IsFinished;
        AudioSource Audio => _audio != null ? _audio : _audio = GetComponent<AudioSource>();

        void Reset()
        {
            Audio.playOnAwake = false;
        }

        void OnEnable()
        {
            if (playOnEnable && Application.isPlaying) Play();
        }

        void OnDisable() => Stop();

        public void Play()
        {
            Stop();
            if (graph == null) return;
            if (bus != null && !bus.Accepts())
            {
                Debug.LogWarning($"[ages] {name}: bus {bus.name} already has {bus.maxVoices} voices", this);
                return;
            }
            _world = AgesAudioGraphWorld.Instance;
            _world.ConfigurationChanged -= OnConfigurationChanged;
            _world.ConfigurationChanged += OnConfigurationChanged;

            var settings = VoiceSettings.Default;
            settings.bus = bus != null ? bus.bus : -1;
            settings.meters = meters || (bus != null && bus.meters);
            settings.seed = unchecked((ulong)seed);
            Voice = _world.CreateVoice(graph, settings);
            foreach (var o in inputs) Apply(o);
            Voice.Triggered += OnTriggered;
            Voice.ValueChanged += OnValueChanged;
            Voice.Finished += OnVoiceFinished;
            _world.Follow(Voice, transform);

            if (bus != null) bus.Add(Voice);
            else
            {
                Audio.clip = null;
                Audio.generator = this;
                Audio.Play();
            }
        }

        public void Stop()
        {
            if (Voice == null) return;
            if (Voice.Bus < 0 && Audio != null) Audio.Stop();
            Voice.Dispose();
            Voice = null;
        }

        void OnConfigurationChanged()
        {
            if (!isActiveAndEnabled || Voice == null) return;
            Voice = null; // the world already freed it
            Play();
        }

        void OnDestroy()
        {
            if (_world != null) _world.ConfigurationChanged -= OnConfigurationChanged;
        }

        void Update()
        {
            if (Voice == null || Voice.Bus < 0) return; // the AudioSource applies its own volume
            float gain = Audio.mute ? 0f : Audio.volume;
            if (gain != _gain) Voice.Gain = _gain = gain;
        }

        void Apply(in InputOverride o)
        {
            int i = graph.FindInput(o.name);
            if (i < 0) return;
            switch (graph.Inputs[i].type)
            {
                case AgesAudiographH.AGES_AG_TYPE_FLOAT: Voice.SetFloat(o.name, o.floatValue); break;
                case AgesAudiographH.AGES_AG_TYPE_TIME: Voice.SetTime(o.name, o.floatValue); break;
                case AgesAudiographH.AGES_AG_TYPE_INT32: Voice.SetInt(o.name, o.intValue); break;
                case AgesAudiographH.AGES_AG_TYPE_ENUM: Voice.SetEnum(o.name, o.intValue); break;
                case AgesAudiographH.AGES_AG_TYPE_BOOL: Voice.SetBool(o.name, o.intValue != 0); break;
                case AgesAudiographH.AGES_AG_TYPE_BUFFER: Voice.SetBuffer(o.name, o.buffer); break;
            }
        }

        void OnTriggered(string output) => triggered.Invoke(output);
        void OnValueChanged(string output, AgesValue value) => OnValue?.Invoke(output, value);
        void OnVoiceFinished() => finished.Invoke();

        // ---- typed controls ---------------------------------------------------

        public void SetFloat(string input, float value) => Voice?.SetFloat(input, value);
        public void SetInt(string input, int value) => Voice?.SetInt(input, value);
        public void SetBool(string input, bool value) => Voice?.SetBool(input, value);
        public void SetEnum(string input, int value) => Voice?.SetEnum(input, value);
        public void SetTime(string input, double seconds) => Voice?.SetTime(input, seconds);
        public void SetBuffer(string input, AgesAudioBuffer buffer) => Voice?.SetBuffer(input, buffer);
        public void Trigger(string input) => Voice?.Trigger(input);
        public void TriggerAt(string input, ulong frame) => Voice?.TriggerAt(input, frame);

        // ---- IAudioGenerator ----------------------------------------------------

        public bool isFinite => false;
        public bool isRealtime => false;
        public DiscreteTime? length => null;

        public GeneratorInstance CreateInstance(ControlContext context, AudioFormat? nestedConfiguration,
                                                GeneratorInstance.CreationParameters creationParameters)
        {
            int channels = graph != null ? Mathf.Max(1, graph.Channels) : 1;
            var realtime = new Realtime
            {
                voice = Voice != null ? Voice.ShimId : 0,
                scratch = new NativeArray<float>(ScratchFrames * 8, Allocator.Persistent),
            };
            return context.AllocateGenerator(realtime, new Control { channels = channels }, nestedConfiguration,
                creationParameters);
        }

        const int ScratchFrames = 1024;

        [BurstCompile(CompileSynchronously = true)]
        struct Realtime : GeneratorInstance.IRealtime
        {
            public int voice;
            public NativeArray<float> scratch;

            public bool isFinite => false;
            public bool isRealtime => false;
            public DiscreteTime? length => null;

            public void Update(UpdatedDataContext context, Pipe pipe) { }

            public GeneratorInstance.Result Process(in RealtimeContext context, Pipe pipe, ChannelBuffer buffer,
                                                    GeneratorInstance.Arguments args)
            {
                int frames = buffer.frameCount, channels = Math.Min(buffer.channelCount, 8);
                var data = (float*)scratch.GetUnsafePtr();
                for (int at = 0; at < frames;)
                {
                    int n = Math.Min(frames - at, ScratchFrames);
                    AudioShim.ages_ag_shim_render_voice_into(voice, data, n, channels);
                    for (int f = 0; f < n; f++)
                        for (int c = 0; c < buffer.channelCount; c++)
                            buffer[c, at + f] = c < channels ? data[f * channels + c] : 0f;
                    at += n;
                }
                return frames;
            }
        }

        struct Control : GeneratorInstance.IControl<Realtime>
        {
            public int channels;

            public void Dispose(ControlContext context, ref Realtime realtime)
            {
                if (realtime.scratch.IsCreated) realtime.scratch.Dispose();
            }

            public void Update(ControlContext context, Pipe pipe) { }
            public Response OnMessage(ControlContext context, Pipe pipe, Message message) => Response.Unhandled;

            public void Configure(ControlContext context, ref Realtime realtime, in AudioFormat format,
                                  out GeneratorInstance.Setup setup, ref GeneratorInstance.Properties properties)
            {
                var mode = channels == 1 ? AudioSpeakerMode.Mono
                    : channels == 4 ? AudioSpeakerMode.Quad
                    : channels == 6 ? AudioSpeakerMode.Mode5point1
                    : channels == 8 ? AudioSpeakerMode.Mode7point1
                    : AudioSpeakerMode.Stereo;
                setup = new GeneratorInstance.Setup(mode, format.sampleRate);
            }
        }
    }
}
