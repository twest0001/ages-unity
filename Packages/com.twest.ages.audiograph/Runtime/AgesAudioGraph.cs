// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Audiograph
{
    /// <summary>One graph input or output, as the editor compiled it.</summary>
    [Serializable]
    public struct GraphVertex
    {
        [Tooltip("Name of the graph input or output, used to set or read it from code.")]
        public string name;
        [Tooltip("Numeric code for the vertex value type, as compiled by the importer.")]
        public int type;           // AGES_AG_TYPE_*
        [Tooltip("Identifier of the enum this vertex uses, when it is an enum input.")]
        public uint enumId;
        [Tooltip("Numeric code for the role of the vertex, as compiled by the importer.")]
        public uint role;          // AGES_AG_ROLE_*
        [Tooltip("Flag bits describing the vertex, as compiled by the importer.")]
        public uint flags;         // AGES_AG_VERTEX_*
        [Tooltip("Default value of the input, stored as raw bits.")]
        public long defaultBits;
    }

    /// <summary>
    /// A compiled audio graph (the importer's product): the blob the library
    /// registers, and its interface, so that nothing has to ask the library what
    /// the graph looks like.
    /// </summary>
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/audiograph/DESIGN.md")]
    [Icon("Packages/com.twest.ages.audiograph/Editor/Icons/AudioGraph.png")]
    public sealed class AgesAudioGraph : ScriptableObject
    {
        [Tooltip("Compiled graph data registered with the audio library; written by the importer.")]
        [SerializeField] byte[] blob = Array.Empty<byte>();
        [Tooltip("Identifier of the compiled graph; written by the importer.")]
        [SerializeField] long graphId;
        [Tooltip("Inputs the graph exposes; written by the importer.")]
        [SerializeField] GraphVertex[] inputs = Array.Empty<GraphVertex>();
        [Tooltip("Outputs the graph exposes; written by the importer.")]
        [SerializeField] GraphVertex[] outputs = Array.Empty<GraphVertex>();
        [Tooltip("Number of audio channels the graph renders.")]
        [SerializeField] int channels;
        [Tooltip("Speaker layout of the rendered audio.")]
        [SerializeField] int layout;
        [Tooltip("Whether the graph plays once and stops instead of running until stopped.")]
        [SerializeField] bool oneShot;
        [Tooltip("Audio buffers embedded in the graph, such as samples it plays back.")]
        [SerializeField] AgesAudioBuffer[] buffers = Array.Empty<AgesAudioBuffer>();

        public byte[] Blob => blob;
        public ulong Id => unchecked((ulong)graphId);
        public IReadOnlyList<GraphVertex> Inputs => inputs;
        public IReadOnlyList<GraphVertex> Outputs => outputs;
        /// <summary>Audio outputs of the graph: 0 (control only), 1, 2, 4, 6 or 8.</summary>
        public int Channels => channels;
        public int Layout => layout;
        public bool OneShot => oneShot;
        /// <summary>Buffers the graph's literals name; registered with the graph.</summary>
        public IReadOnlyList<AgesAudioBuffer> Buffers => buffers;

        public int FindInput(string name)
        {
            for (int i = 0; i < inputs.Length; i++)
                if (inputs[i].name == name) return i;
            return -1;
        }

        public int FindOutput(string name)
        {
            for (int i = 0; i < outputs.Length; i++)
                if (outputs[i].name == name) return i;
            return -1;
        }

        public bool HasRole(uint role)
        {
            foreach (var v in inputs)
                if (v.role == role) return true;
            return false;
        }

        /// <summary>Fill the asset from a compile (importer, validators, runtime tools).</summary>
        public void Set(ulong id, byte[] compiled, GraphVertex[] graphInputs, GraphVertex[] graphOutputs,
                        int graphChannels, int graphLayout, bool isOneShot, AgesAudioBuffer[] referenced = null)
        {
            graphId = unchecked((long)id);
            blob = compiled;
            inputs = graphInputs;
            outputs = graphOutputs;
            channels = graphChannels;
            layout = graphLayout;
            oneShot = isOneShot;
            buffers = referenced ?? Array.Empty<AgesAudioBuffer>();
        }

        /// <summary>FNV-1a 64 of a stable key (an asset GUID, or a name for runtime graphs).</summary>
        public static ulong StableId(string key)
        {
            ulong h = 14695981039346656037ul;
            foreach (byte b in System.Text.Encoding.UTF8.GetBytes(key ?? ""))
                h = unchecked((h ^ b) * 1099511628211ul);
            return h == 0 ? 1 : h;
        }
    }
}
