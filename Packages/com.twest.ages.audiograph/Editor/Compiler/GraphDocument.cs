// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>
    /// A graph before compiling: what the visual editor holds, flattened to
    /// plain data. Also readable from JSON (JsonUtility), which tests and scripts
    /// use. A value is written as text and parsed by the vertex's type:
    /// "220", "true", "1,2,3" (arrays), an enum name or number, a buffer id.
    /// </summary>
    [Serializable]
    public sealed class GraphDocument
    {
        /// <summary>"None", "Mono", "Stereo", "Quad", "5.1", "7.1", or empty: from the channel outputs.</summary>
        public string layout;
        public List<DocInput> inputs = new List<DocInput>();
        public List<DocNode> nodes = new List<DocNode>();
        public List<DocVariable> variables = new List<DocVariable>();
        public List<DocOutput> outputs = new List<DocOutput>();
        public List<DocOrder> order = new List<DocOrder>();
    }

    [Serializable]
    public sealed class DocInput
    {
        public string name;
        public string type;     // Trigger, Float, Int32, Bool, Time, Enum, Buffer, String; "[]" for arrays
        public string value;    // default; empty = the type's zero
        public string role;     // None, Play, Azimuth, Elevation, Distance
        public bool constructor;
        public bool isPrivate;
        public int capacity;    // arrays: elements reserved per instance
        public AgesAudioBuffer buffer; // default of a Buffer input
    }

    [Serializable]
    public sealed class DocNode
    {
        public string id;       // unique in the document; names edges and order
        public long uid;        // stable across edits (live update, probes); 0 = from the index
        public string op;
        public string name;     // debug name
        public string variable; // ages.var.* nodes
        public List<DocPin> pins = new List<DocPin>();
    }

    /// <summary>An explicitly set op input: a node output, a graph input or a value.</summary>
    [Serializable]
    public sealed class DocPin
    {
        public string name;
        public string from;     // "nodeId.OutputName"
        public string input;    // graph input name
        public string value;
        public AgesAudioBuffer buffer;
    }

    [Serializable]
    public sealed class DocVariable
    {
        public string name;
        public string type;
        public string value;
        public int capacity;
    }

    [Serializable]
    public sealed class DocOutput
    {
        public string name;
        public string type;
        public string role;     // None, Finished, Channel0..Channel7
        public bool watch;
        public string from;
        public string input;
        public string value;
    }

    [Serializable]
    public sealed class DocOrder
    {
        public string before;
        public string after;
    }

    public enum DiagnosticSeverity { Warning, Error }

    public readonly struct GraphDiagnostic
    {
        public readonly DiagnosticSeverity Severity;
        /// <summary>Node id or graph vertex name the message is about; may be null.</summary>
        public readonly string Subject;
        public readonly string Message;

        public GraphDiagnostic(DiagnosticSeverity severity, string subject, string message)
        {
            Severity = severity;
            Subject = subject;
            Message = message;
        }

        public override string ToString() => Subject == null ? Message : $"{Subject}: {Message}";
    }
}
