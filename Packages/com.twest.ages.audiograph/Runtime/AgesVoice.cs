// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Audiograph
{
    /// <summary>A value a graph output reported.</summary>
    public readonly struct AgesValue
    {
        public readonly int Type;   // AGES_AG_TYPE_*
        public readonly ulong Bits;

        public AgesValue(int type, ulong bits)
        {
            Type = type;
            Bits = bits;
        }

        public float Float => BitConverter.Int32BitsToSingle(unchecked((int)Bits));
        public int Int => unchecked((int)Bits);
        public bool Bool => Bits != 0;
        public double Time => BitConverter.Int64BitsToDouble(unchecked((long)Bits));
        public override string ToString()
        {
            switch (Type)
            {
                case AgesAudiographH.AGES_AG_TYPE_FLOAT: return Float.ToString("g6");
                case AgesAudiographH.AGES_AG_TYPE_TIME: return Time.ToString("g9") + " s";
                case AgesAudiographH.AGES_AG_TYPE_BOOL: return Bool ? "true" : "false";
                default: return Int.ToString();
            }
        }
    }

    /// <summary>How to start a voice.</summary>
    public struct VoiceSettings
    {
        /// <summary>Mixer bus of the "AGES Graph Bus" effect, or -1 for a source of its own.</summary>
        public int bus;
        public bool play;           // fire the graph's PLAY input at the first block
        public bool meters;         // report peak and RMS per channel
        public ulong seed;          // 0 = derived by the library
        public static VoiceSettings Default => new VoiceSettings { bus = -1, play = true };
    }

    /// <summary>
    /// One playing instance of a graph: the library instance and its voice in the
    /// shim. Main thread only. Made by AgesAudioGraphWorld.
    /// </summary>
    public sealed unsafe class AgesVoice : IDisposable
    {
        readonly AgesAudioGraphWorld _world;
        readonly VoiceSettings _settings;

        public AgesAudioGraph Graph { get; }
        public AgesAgInstance Instance { get; private set; }
        /// <summary>The shim's voice id, 0 once disposed.</summary>
        public int ShimId { get; private set; }
        public int Bus => _settings.bus;
        public bool IsAlive => ShimId != 0;
        public bool IsFinished { get; private set; }
        /// <summary>Last reported peak and RMS per output channel (meters on).</summary>
        public readonly float[] Peak = new float[8], Rms = new float[8];

        public event Action<string> Triggered;
        public event Action<string, AgesValue> ValueChanged;
        public event Action Finished;
        /// <summary>A probe slot reported (see Probe).</summary>
        public event Action<int, AgesValue> Probed;

        internal AgesVoice(AgesAudioGraphWorld world, AgesAudioGraph graph, in VoiceSettings settings)
        {
            _world = world;
            Graph = graph;
            _settings = settings;
        }

        internal void Created(AgesAgInstance instance, int shimId)
        {
            Instance = instance;
            ShimId = shimId;
            IsFinished = false;
        }

        internal void Gone()
        {
            Instance = default;
            ShimId = 0;
        }

        internal VoiceSettings Settings => _settings;

        // ---- commands -------------------------------------------------------

        void Post(int kind, int index, int type, ulong bits, ulong atFrame)
        {
            if (!IsAlive) return;
            var command = new AgesAgCommand
            {
                instance = Instance, kind = kind, index = (uint)index, type = type, bits = bits, at_frame = atFrame,
            };
            _world.Post(command, Graph);
        }

        bool Input(string name, int type, out int index)
        {
            index = Graph.FindInput(name);
            if (index >= 0 && Graph.Inputs[index].type == type) return true;
            Debug.LogWarning(index < 0
                ? $"[ages] {Graph.name} has no input '{name}'"
                : $"[ages] {Graph.name}: input '{name}' is not of that type", Graph);
            return false;
        }

        void Set(string name, int type, ulong bits)
        {
            if (Input(name, type, out int i)) Post(AgesAudiographH.AGES_AG_CMD_SET, i, type, bits, 0);
        }

        public void SetFloat(string name, float value) =>
            Set(name, AgesAudiographH.AGES_AG_TYPE_FLOAT, unchecked((uint)BitConverter.SingleToInt32Bits(value)));

        public void SetInt(string name, int value) => Set(name, AgesAudiographH.AGES_AG_TYPE_INT32, unchecked((uint)value));
        public void SetEnum(string name, int value) => Set(name, AgesAudiographH.AGES_AG_TYPE_ENUM, unchecked((uint)value));
        public void SetBool(string name, bool value) => Set(name, AgesAudiographH.AGES_AG_TYPE_BOOL, value ? 1u : 0u);

        public void SetTime(string name, double seconds) =>
            Set(name, AgesAudiographH.AGES_AG_TYPE_TIME, unchecked((ulong)BitConverter.DoubleToInt64Bits(seconds)));

        public void SetBuffer(string name, AgesAudioBuffer buffer) =>
            Set(name, AgesAudiographH.AGES_AG_TYPE_BUFFER, buffer != null ? _world.Register(buffer) : 0);

        /// <summary>Fire a trigger input at the next block.</summary>
        public void Trigger(string name) => TriggerAt(name, 0);

        /// <summary>Fire a trigger input at an exact frame of this voice's clock (FramesRendered).</summary>
        public void TriggerAt(string name, ulong frame)
        {
            if (Input(name, AgesAudiographH.AGES_AG_TYPE_TRIGGER, out int i))
                Post(AgesAudiographH.AGES_AG_CMD_TRIGGER, i, AgesAudiographH.AGES_AG_TYPE_TRIGGER, 1, frame);
        }

        /// <summary>Restart the graph: every op resets, inputs keep their values, PLAY fires again.</summary>
        public void Restart()
        {
            IsFinished = false;
            Post(AgesAudiographH.AGES_AG_CMD_RESET, 0, 0, 0, 0);
        }

        /// <summary>Report the value (or level) of a node output; uid 0 clears the slot.</summary>
        public void Probe(int slot, ulong nodeUid, int output) =>
            Post(AgesAudiographH.AGES_AG_CMD_PROBE, slot, output, nodeUid, 0);

        public float Gain
        {
            set { if (IsAlive) AudioShim.ages_ag_shim_voice_gain(ShimId, value); }
        }

        /// <summary>Frames the library has rendered for this voice (its own clock).</summary>
        public ulong FramesRendered => IsAlive ? _world.Info(this).frames_rendered : 0;

        /// <summary>Stop and free the voice. Returns after the audio thread has let go of it.</summary>
        public void Dispose() => _world.Destroy(this);

        // ---- events -----------------------------------------------------------

        internal void Receive(in ShimEvent e)
        {
            switch (e.kind)
            {
                case AgesAudiographH.AGES_AG_EVENT_TRIGGER:
                    if (e.index < Graph.Outputs.Count) Triggered?.Invoke(Graph.Outputs[(int)e.index].name);
                    break;
                case AgesAudiographH.AGES_AG_EVENT_VALUE:
                    if (e.index < Graph.Outputs.Count)
                        ValueChanged?.Invoke(Graph.Outputs[(int)e.index].name, new AgesValue(e.type, e.bits));
                    break;
                case AgesAudiographH.AGES_AG_EVENT_METER:
                    if (e.index < 8)
                    {
                        Peak[e.index] = BitConverter.Int32BitsToSingle(unchecked((int)e.bits));
                        Rms[e.index] = BitConverter.Int32BitsToSingle(unchecked((int)(e.bits >> 32)));
                    }
                    break;
                case AgesAudiographH.AGES_AG_EVENT_PROBE:
                    Probed?.Invoke((int)e.index, new AgesValue(e.type, e.bits));
                    break;
                case AgesAudiographH.AGES_AG_EVENT_FINISHED:
                    IsFinished = true;
                    Finished?.Invoke();
                    break;
            }
        }
    }
}
