// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ages.Anim;
using UnityEngine;

namespace Ages.Rigvm
{
    /// <summary>
    /// Builds a graph from code and compiles it. Nodes and pins are named as the
    /// library reports them ("rig.set_transform", "value").
    /// </summary>
    public sealed unsafe class RigGraphBuilder
    {
        public sealed class NodeType
        {
            public string Name;
            public uint Id;
            public readonly List<(string name, int type, int direction)> Pins = new List<(string, int, int)>();

            public int Pin(string pin, int direction)
            {
                for (int i = 0; i < Pins.Count; i++)
                    if (Pins[i].name == pin && (Pins[i].direction & direction) != 0) return i;
                throw new ArgumentException($"{Name} has no pin '{pin}' in that direction");
            }
        }

        readonly Dictionary<string, NodeType> _types = new Dictionary<string, NodeType>();
        readonly List<NodeType> _nodeTypes = new List<NodeType>();
        readonly List<AgesRigvmNodeDesc> _nodes = new List<AgesRigvmNodeDesc>();
        readonly List<AgesRigvmLinkDesc> _links = new List<AgesRigvmLinkDesc>();
        readonly List<AgesRigvmDefaultDesc> _defaults = new List<AgesRigvmDefaultDesc>();
        readonly List<(string name, AgesRigvmVariableDesc desc)> _variables = new List<(string, AgesRigvmVariableDesc)>();

        public RigGraphBuilder()
        {
            var library = RigVmLibrary.Handle;
            library.Complete();
            uint count;
            AgesCore.Check(library.Api.node_type_count(library.Context, &count), "node_type_count");
            for (uint i = 0; i < count; i++)
            {
                var info = new AgesRigvmNodeTypeInfo { size = (uint)sizeof(AgesRigvmNodeTypeInfo) };
                AgesCore.Check(library.Api.node_type_info(library.Context, i, &info), "node_type_info");
                var type = new NodeType { Name = AgesCore.FromUtf8(info.name, 64), Id = info.type_id };
                for (uint p = 0; p < info.pin_count; p++)
                {
                    var pin = new AgesRigvmPinInfo();
                    AgesCore.Check(library.Api.node_type_pin(library.Context, type.Id, p, &pin), "node_type_pin");
                    type.Pins.Add((AgesCore.FromUtf8(pin.name, 48), pin.type, pin.direction));
                }
                _types[type.Name] = type;
            }
        }

        public IEnumerable<NodeType> Types => _types.Values;

        /// <summary>Returns the node's index.</summary>
        public int Add(string type, int valueType = 0, uint arg = 0, uint maxSlices = 0)
        {
            if (!_types.TryGetValue(type, out var t)) throw new ArgumentException($"unknown node type '{type}'");
            _nodes.Add(new AgesRigvmNodeDesc
            {
                type_id = t.Id,
                node_id = (uint)_nodes.Count + 1,
                value_type = valueType,
                arg = arg,
                max_slices = maxSlices,
            });
            _nodeTypes.Add(t);
            return _nodes.Count - 1;
        }

        public void Link(int from, string fromPin, int to, string toPin) => _links.Add(new AgesRigvmLinkDesc
        {
            from_node = (uint)from,
            from_pin = (uint)_nodeTypes[from].Pin(fromPin, AgesRigvmH.AGES_RIGVM_PIN_OUTPUT),
            to_node = (uint)to,
            to_pin = (uint)_nodeTypes[to].Pin(toPin, AgesRigvmH.AGES_RIGVM_PIN_INPUT),
        });

        void Default(int node, string pin, int type, uint* words, int count)
        {
            var d = new AgesRigvmDefaultDesc
            {
                node = (uint)node,
                pin = (uint)_nodeTypes[node].Pin(pin, AgesRigvmH.AGES_RIGVM_PIN_INPUT),
                type = type,
            };
            for (int i = 0; i < count; i++) d.value[i] = words[i];
            _defaults.Add(d);
        }

        public void Set(int node, string pin, bool value)
        {
            uint word = value ? 1u : 0u;
            Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_BOOL, &word, 1);
        }

        public void Set(int node, string pin, int value) => Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_INT, (uint*)&value, 1);
        public void Set(int node, string pin, float value) => Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_FLOAT, (uint*)&value, 1);
        public void Set(int node, string pin, Vector3 value) => Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_VEC3, (uint*)&value, 3);
        public void Set(int node, string pin, Quaternion value) => Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_QUAT, (uint*)&value, 4);

        public void Set(int node, string pin, AgesTransform value) =>
            Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_TRANSFORM, (uint*)&value, 12);

        public void SetName(int node, string pin, string name)
        {
            uint id = AgesCore.NameId(name);
            Default(node, pin, AgesRigvmH.AGES_RIGVM_TYPE_NAME, &id, 1);
        }

        /// <summary>Returns the variable index, the `arg` of var.get and var.set.</summary>
        public uint Variable(string name, int type, Vector4 value, bool isPublic = true)
        {
            var d = new AgesRigvmVariableDesc { type = type, flags = isPublic ? AgesRigvmH.AGES_RIGVM_VARIABLE_PUBLIC : 0u };
            var words = (uint*)&value;
            for (int i = 0; i < 4; i++) d.value[i] = words[i];
            _variables.Add((name, d));
            return (uint)_variables.Count - 1;
        }

        /// <summary>The program blob, or null with the reasons in <paramref name="messages"/>.</summary>
        public byte[] Compile(List<string> messages)
        {
            var library = RigVmLibrary.Handle;
            library.Complete();
            var nodes = _nodes.ToArray();
            var links = _links.ToArray();
            var defaults = _defaults.ToArray();
            var variables = new AgesRigvmVariableDesc[_variables.Count];
            var pins = new List<GCHandle>();
            var diagnostics = new AgesRigvmDiagnostic[64];
            uint count = 0;
            try
            {
                for (int i = 0; i < variables.Length; i++)
                {
                    var pin = GCHandle.Alloc(AgesCore.Utf8(_variables[i].name), GCHandleType.Pinned);
                    pins.Add(pin);
                    variables[i] = _variables[i].desc;
                    variables[i].name = (byte*)pin.AddrOfPinnedObject();
                }
                fixed (AgesRigvmNodeDesc* n = nodes)
                fixed (AgesRigvmLinkDesc* l = links)
                fixed (AgesRigvmDefaultDesc* d = defaults)
                fixed (AgesRigvmVariableDesc* v = variables)
                fixed (AgesRigvmDiagnostic* diag = diagnostics)
                {
                    var desc = new AgesRigvmGraphDesc
                    {
                        size = (uint)sizeof(AgesRigvmGraphDesc),
                        version = AgesRigvmH.AGES_RIGVM_GRAPH_DESC_VERSION,
                        node_count = (uint)nodes.Length,
                        link_count = (uint)links.Length,
                        default_count = (uint)defaults.Length,
                        variable_count = (uint)variables.Length,
                        nodes = n, links = l, defaults = d, variables = v,
                    };
                    var copy = desc;
                    var first = diag;
                    uint total = 0;
                    try
                    {
                        return AgesCook.Run("rigvm compile", writer =>
                        {
                            var g = copy;
                            uint c = 0;
                            int result = library.Api.compile(library.Context, &g, first, 64, &c, writer);
                            total = c;
                            return result;
                        });
                    }
                    catch (Exception e)
                    {
                        count = total;
                        messages?.Add(e.Message);
                        return null;
                    }
                    finally
                    {
                        count = total;
                    }
                }
            }
            finally
            {
                foreach (var pin in pins) pin.Free();
                for (int i = 0; i < count && i < diagnostics.Length; i++)
                {
                    var item = diagnostics[i];
                    messages?.Add($"node {item.node_id} pin {item.pin}: {AgesCore.FromUtf8(item.message, 112)}");
                }
            }
        }
    }
}
