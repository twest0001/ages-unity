// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using UnityEngine;

namespace Ages.Texgraph
{
    /// <summary>Writes the graph blob of ages_texgraph.h. Not for per-frame use.</summary>
    public sealed class TextureGraphBuilder
    {
        struct Binding { public int Kind; public uint A, B; }
        struct Node { public ulong Uid; public TextureGraphOp Op; public Binding[] Bindings; public int SizeMode, SizeX, SizeY, Format; public uint Seed, Name; }
        struct Literal { public int Type; public uint Count, Offset; public Vector4 Value; }
        struct Param { public uint NameId, Name; public int Type; public uint EnumId; public Vector4 Default; public float Min, Max; public uint DefLiteral; }
        struct Output { public uint NameId, Name, Node; public int Log2W, Log2H, Format; public uint Flags; }

        readonly Dictionary<string, TextureGraphOp> _ops;
        readonly List<Node> _nodes = new List<Node>();
        readonly List<Literal> _literals = new List<Literal>();
        readonly List<Param> _params = new List<Param>();
        readonly List<Output> _outputs = new List<Output>();
        readonly MemoryStream _data = new MemoryStream();
        readonly MemoryStream _strings = new MemoryStream();

        public int DefaultFormat = AgesTexgraphH.AGES_TG_FORMAT_AUTO;
        public int Log2Width = 10, Log2Height = 10;

        public TextureGraphBuilder(Dictionary<string, TextureGraphOp> ops)
        {
            _ops = ops;
            _strings.WriteByte(0);
        }

        /// <summary>Adds a node of op `name` ("ages.tg.blend") and returns its index.</summary>
        public int AddNode(string name, ulong uid, int sizeMode = 0, int sizeX = 0, int sizeY = 0, int format = 0, uint seed = 0)
        {
            if (!_ops.TryGetValue(name, out var op)) throw new ArgumentException("unknown texture graph node " + name);
            _nodes.Add(new Node { Uid = uid, Op = op, Bindings = new Binding[op.Pins.Length], SizeMode = sizeMode,
                                  SizeX = sizeX, SizeY = sizeY, Format = format, Seed = seed });
            return _nodes.Count - 1;
        }

        int Pin(int node, string key)
        {
            int pin = _nodes[node].Op.IndexOf(key);
            if (pin < 0) throw new ArgumentException($"{_nodes[node].Op.Name} has no pin {key}");
            return pin;
        }

        public void Connect(int node, string key, int source) =>
            _nodes[node].Bindings[Pin(node, key)] = new Binding { Kind = AgesTexgraphH.AGES_TG_BIND_EDGE, A = (uint)source };

        public void Set(int node, string key, Vector4 value)
        {
            int pin = Pin(node, key);
            int type = _nodes[node].Op.Pins[pin].Type;
            // An image input takes a colour as its constant fallback.
            if (type == AgesTexgraphH.AGES_TG_TYPE_IMAGE) type = AgesTexgraphH.AGES_TG_TYPE_COLOR;
            BindLiteral(node, pin, AddLiteral(type, 1, 0, value));
        }

        public void SetImage(int node, string key, ulong imageId) =>
            BindLiteral(node, Pin(node, key), AddRef(AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF, imageId));

        public void SetHost(int node, string key, ulong hostId) =>
            BindLiteral(node, Pin(node, key), AddRef(AgesTexgraphH.AGES_TG_TYPE_HOST_REF, hostId));

        public void SetGradient(int node, string key, Gradient gradient)
        {
            var times = new SortedSet<float>();
            foreach (var k in gradient.colorKeys) times.Add(k.time);
            foreach (var k in gradient.alphaKeys) times.Add(k.time);
            uint offset = Align(_data);
            var w = new BinaryWriter(_data);
            foreach (float t in times)
            {
                Color c = gradient.Evaluate(t).linear;
                w.Write(t); w.Write(c.r); w.Write(c.g); w.Write(c.b); w.Write(c.a);
            }
            BindLiteral(node, Pin(node, key), AddLiteral(AgesTexgraphH.AGES_TG_TYPE_GRADIENT, (uint)times.Count, offset, default));
        }

        public void SetCurve(int node, string key, AnimationCurve curve)
        {
            uint offset = Align(_data);
            var w = new BinaryWriter(_data);
            foreach (var k in curve.keys)
            {
                w.Write(k.time); w.Write(k.value);
                w.Write(float.IsInfinity(k.inTangent) ? 0f : k.inTangent);
                w.Write(float.IsInfinity(k.outTangent) ? 0f : k.outTangent);
            }
            BindLiteral(node, Pin(node, key), AddLiteral(AgesTexgraphH.AGES_TG_TYPE_CURVE, (uint)curve.length, offset, default));
        }

        /// <summary>Exposes a graph parameter and returns its index.</summary>
        public int AddParam(string name, int type, Vector4 def, float min = 0, float max = 0, uint enumId = 0, ulong refDefault = 0)
        {
            uint literal = type == AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF && refDefault != 0
                ? AddRef(type, refDefault) : AgesTexgraphH.AGES_TG_NONE;
            _params.Add(new Param { NameId = AgesCore.NameId(name), Name = AddString(name), Type = type, Default = def,
                                    Min = min, Max = max, EnumId = enumId, DefLiteral = literal });
            return _params.Count - 1;
        }

        public void BindParam(int node, string key, int param) =>
            _nodes[node].Bindings[Pin(node, key)] = new Binding { Kind = AgesTexgraphH.AGES_TG_BIND_PARAM, A = (uint)param };

        public void AddOutput(string name, int node, uint flags = 0, int log2Width = 0, int log2Height = 0, int format = 0) =>
            _outputs.Add(new Output { NameId = AgesCore.NameId(name), Name = AddString(name), Node = (uint)node,
                                      Flags = flags, Log2W = log2Width, Log2H = log2Height, Format = format });

        public byte[] Build()
        {
            const int Header = 72;
            var body = new MemoryStream();
            var w = new BinaryWriter(body);
            uint bindingBegin = 0;
            Align(body);
            foreach (var n in _nodes)
            {
                w.Write(n.Uid); w.Write(n.Op.KindId); w.Write(n.Op.Version); w.Write(bindingBegin); w.Write((uint)n.Bindings.Length);
                w.Write(n.SizeMode); w.Write(n.SizeX); w.Write(n.SizeY); w.Write(n.Format); w.Write(n.Name); w.Write(n.Seed);
                w.Write(0u); w.Write(0u);
                bindingBegin += (uint)n.Bindings.Length;
            }
            Align(body);
            foreach (var n in _nodes)
                foreach (var b in n.Bindings) { w.Write(b.Kind); w.Write(b.A); w.Write(b.B); w.Write(0u); }
            Align(body);
            foreach (var p in _params)
            {
                w.Write(p.NameId); w.Write(p.Name); w.Write(p.Type); w.Write(p.EnumId); Write(w, p.Default);
                w.Write(p.Min); w.Write(p.Max); w.Write(p.DefLiteral); w.Write(0u);
            }
            Align(body);
            foreach (var o in _outputs)
            {
                w.Write(o.NameId); w.Write(o.Name); w.Write(o.Node); w.Write(0u);
                w.Write(o.Log2W); w.Write(o.Log2H); w.Write(o.Format); w.Write(o.Flags);
            }
            Align(body);
            foreach (var l in _literals) { w.Write(l.Type); w.Write(l.Count); w.Write(l.Offset); w.Write(0u); Write(w, l.Value); }
            Align(body);
            body.Write(_data.GetBuffer(), 0, (int)_data.Length);
            Align(body);
            body.Write(_strings.GetBuffer(), 0, (int)_strings.Length);
            Align(body);

            var bytes = body.ToArray();
            ulong hash = 14695981039346656037UL;
            foreach (byte b in bytes) hash = unchecked((hash ^ b) * 1099511628211UL);

            var blob = new MemoryStream();
            var h = new BinaryWriter(blob);
            h.Write(0x52475441u); // 'ATGR'
            h.Write(AgesTexgraphH.AGES_TG_GRAPH_VERSION); h.Write((uint)Header); h.Write((uint)(Header + bytes.Length));
            h.Write(hash);
            h.Write((uint)_nodes.Count); h.Write(bindingBegin); h.Write((uint)_params.Count); h.Write((uint)_outputs.Count);
            h.Write((uint)_literals.Count); h.Write((uint)_data.Length); h.Write((uint)_strings.Length);
            h.Write(DefaultFormat); h.Write(Log2Width); h.Write(Log2Height); h.Write(0u); h.Write(0u);
            h.Write(bytes);
            return blob.ToArray();
        }

        static void Write(BinaryWriter w, Vector4 v) { w.Write(v.x); w.Write(v.y); w.Write(v.z); w.Write(v.w); }

        static uint Align(MemoryStream s)
        {
            while ((s.Length & 7) != 0) s.WriteByte(0);
            return (uint)s.Length;
        }

        uint AddString(string s)
        {
            uint offset = (uint)_strings.Length;
            var bytes = Encoding.UTF8.GetBytes(s ?? "");
            _strings.Write(bytes, 0, bytes.Length);
            _strings.WriteByte(0);
            return offset;
        }

        uint AddLiteral(int type, uint count, uint offset, Vector4 value)
        {
            _literals.Add(new Literal { Type = type, Count = count, Offset = offset, Value = value });
            return (uint)_literals.Count - 1;
        }

        uint AddRef(int type, ulong id)
        {
            uint offset = Align(_data);
            new BinaryWriter(_data).Write(id);
            return AddLiteral(type, 1, offset, default);
        }

        void BindLiteral(int node, int pin, uint literal) =>
            _nodes[node].Bindings[pin] = new Binding { Kind = AgesTexgraphH.AGES_TG_BIND_LITERAL, A = literal };
    }
}
