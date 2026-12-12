// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>One selectable asset of a spawner node (ages_pcg_spawn_entry).</summary>
    public struct SpawnEntry
    {
        /// <summary>Names a mesh or prefab entry of the graph asset.</summary>
        public ulong assetId;
        /// <summary>Relative selection weight; an entry with weight 0 is never selected.</summary>
        public int weight;
        /// <summary>For the weighted-by-category selector; null otherwise.</summary>
        public string category;
        /// <summary>Bounds of the asset, for "apply mesh bounds to points".</summary>
        public Bounds localBounds;

        public SpawnEntry(ulong assetId, int weight = 1, Bounds localBounds = default, string category = null)
        {
            this.assetId = assetId;
            this.weight = weight;
            this.localBounds = localBounds;
            this.category = category;
        }
    }

    /// <summary>
    /// Writes a graph blob (ages_pcg_graph.h) from code. The editor's cooker and
    /// code-built graphs use the same class.
    /// <code>
    /// var g = new GraphBlobBuilder("Forest");
    /// var sources = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_GET_SOURCES, NodeDefaults.GetSources());
    /// var sampler = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER, NodeDefaults.SurfaceSampler());
    /// g.Connect(sources, "Out", sampler, "Surface");
    /// byte[] blob = g.Build();
    /// </code>
    /// Every node gets the standard pins of its kind (<see cref="NodeCatalog"/>),
    /// plus an INPUT and an OUTPUT node. All lengths are Unity units.
    /// </summary>
    public sealed unsafe class GraphBlobBuilder
    {
        sealed class Node
        {
            public uint4 uid;
            public int kind;
            public uint version = 1;
            public byte[] settings = Array.Empty<byte>();
            public uint flags;
            public int seed;
            public uint gridM;
            public string title;
            public readonly List<AgesPcgPinDef> pins = new List<AgesPcgPinDef>();
        }

        readonly List<Node> _nodes = new List<Node>();
        readonly List<(int fromNode, int fromPin, int toNode, int toPin)> _edges = new List<(int, int, int, int)>();
        readonly List<AgesPcgParamDef> _params = new List<AgesPcgParamDef>();
        readonly List<AgesPcgGridRadius> _radii = new List<AgesPcgGridRadius>();
        readonly List<byte> _data = new List<byte>(); // arrays that settings refer to
        readonly List<byte> _strings = new List<byte>();
        readonly Dictionary<string, uint> _stringOffsets = new Dictionary<string, uint>();
        readonly uint _name;

        /// <summary>Node index of the graph's INPUT node, or -1.</summary>
        public int Input { get; private set; } = -1;
        /// <summary>Node index of the graph's OUTPUT node, or -1.</summary>
        public int Output { get; private set; } = -1;
        /// <summary>Partition grid in metres used when a generator does not set one; 0 = unbounded.</summary>
        public uint DefaultGrid;
        /// <summary>AGES_PCG_GRAPH_*.</summary>
        public uint Flags;
        /// <summary>Authoring id of the graph (opaque to the library).</summary>
        public uint4 GraphUid;

        public int NodeCount => _nodes.Count;

        public GraphBlobBuilder(string name = "", bool addInputOutput = true)
        {
            Text(""); // offset 0 is the empty string
            _name = Text(name ?? "");
            if (!addInputOutput) return;
            AddNode(AgesPcgNodesH.AGES_PCG_NODE_INPUT);
            AddNode(AgesPcgNodesH.AGES_PCG_NODE_OUTPUT);
        }

        /// <summary>The seed the editor gives a new node of a kind: FNV-1a of its name.</summary>
        public static int DefaultSeed(int kind) =>
            unchecked((int)AgesCore.NameId(NodeCatalog.Find(kind)?.Name ?? ""));

        /// <summary>Offset of a string in the string section (equal strings share it). null = AGES_PCG_NONE.</summary>
        public uint Text(string s)
        {
            if (s == null) return AgesPcgH.AGES_PCG_NONE;
            if (_stringOffsets.TryGetValue(s, out uint at)) return at;
            at = (uint)_strings.Count;
            _strings.AddRange(Encoding.UTF8.GetBytes(s));
            _strings.Add(0);
            _stringOffsets.Add(s, at);
            return at;
        }

        /// <summary>Appends an array to the settings section; returns its 8-aligned offset.</summary>
        public ulong Data<T>(ReadOnlySpan<T> items) where T : unmanaged
        {
            Pad(_data);
            ulong offset = (ulong)_data.Count;
            fixed (T* p = items) Append(_data, p, (long)items.Length * sizeof(T));
            return offset;
        }

        public ulong Data<T>(T[] items) where T : unmanaged => Data((ReadOnlySpan<T>)items);

        /// <summary>Adds a node with its kind's standard pins and no settings (the library's defaults apply).</summary>
        public int AddNode(int kind, int? seed = null, uint flags = 0, string title = null)
        {
            var info = NodeCatalog.Find(kind);
            var node = new Node
            {
                kind = kind,
                flags = flags,
                seed = seed ?? DefaultSeed(kind),
                title = title,
                uid = new uint4((uint)_nodes.Count + 1, 0, 0, 0),
            };
            _nodes.Add(node);
            int index = _nodes.Count - 1;
            if (info != null)
                foreach (var pin in info.Pins) AddPin(index, pin.Label, pin.Output, pin.DataMask, pin.Flags);
            if (kind == AgesPcgNodesH.AGES_PCG_NODE_INPUT) Input = index;
            if (kind == AgesPcgNodesH.AGES_PCG_NODE_OUTPUT) Output = index;
            return index;
        }

        /// <summary>Adds a node with a settings struct of ages_pcg_nodes.h.</summary>
        public int AddNode<T>(int kind, in T settings, int? seed = null, uint flags = 0, string title = null) where T : unmanaged
        {
            int node = AddNode(kind, seed, flags, title);
            SetSettings(node, settings);
            return node;
        }

        public void SetSettings<T>(int node, in T settings, uint version = 1) where T : unmanaged
        {
            var bytes = new byte[sizeof(T)];
            fixed (byte* p = bytes) *(T*)p = settings;
            _nodes[node].settings = bytes;
            _nodes[node].version = version;
        }

        /// <summary>The editor's node id (any 128-bit value), echoed back by diagnostics tools.</summary>
        public void SetUid(int node, uint4 uid) => _nodes[node].uid = uid;

        public void SetGrid(int node, uint gridMetres) => _nodes[node].gridM = gridMetres;

        /// <summary>Adds a pin, or replaces the mask and flags of the pin with the same label and direction.</summary>
        public void AddPin(int node, string label, bool output, uint dataMask, uint pinFlags = 0,
                           uint overrideField = AgesPcgH.AGES_PCG_NONE)
        {
            var def = new AgesPcgPinDef
            {
                node = (uint)node,
                label = AgesCore.NameId(label),
                direction = output ? AgesPcgGraphH.AGES_PCG_PIN_OUT : AgesPcgGraphH.AGES_PCG_PIN_IN,
                data_mask = dataMask,
                flags = pinFlags,
                override_field = overrideField,
            };
            int at = FindPin(node, def.label, def.direction);
            if (at < 0) _nodes[node].pins.Add(def);
            else _nodes[node].pins[at] = def;
        }

        /// <summary>An input pin whose first parameter value replaces the settings field at `fieldOffset`.</summary>
        public void AddOverridePin(int node, string label, uint fieldOffset,
                                   uint dataMask = AgesPcgH.AGES_PCG_DATA_PARAM) =>
            AddPin(node, label, false, dataMask, AgesPcgGraphH.AGES_PCG_PINF_OVERRIDE, fieldOffset);

        int FindPin(int node, uint label, int direction)
        {
            var pins = _nodes[node].pins;
            for (int i = 0; i < pins.Count; i++)
                if (pins[i].label == label && pins[i].direction == direction) return i;
            return -1;
        }

        /// <summary>An edge from an output pin to an input pin. Edge order is the input's data order.</summary>
        public void Connect(int fromNode, string fromPin, int toNode, string toPin)
        {
            int from = FindPin(fromNode, AgesCore.NameId(fromPin), AgesPcgGraphH.AGES_PCG_PIN_OUT);
            int to = FindPin(toNode, AgesCore.NameId(toPin), AgesPcgGraphH.AGES_PCG_PIN_IN);
            if (from < 0) throw new ArgumentException($"node {fromNode} has no output pin '{fromPin}'");
            if (to < 0) throw new ArgumentException($"node {toNode} has no input pin '{toPin}'");
            _edges.Add((fromNode, from, toNode, to));
        }

        // ---- spawners ------------------------------------------------------------

        /// <summary>
        /// A mesh or prefab spawner. `settings` supplies the selector options; its entry and
        /// packer arrays are filled from the arguments. `packedAttributes` are attribute
        /// selectors written into per-instance custom floats, in order.
        /// </summary>
        public int AddSpawner(int kind, IReadOnlyList<SpawnEntry> entries, AgesPcgSpawnerSettings settings,
                              IReadOnlyList<string> packedAttributes = null, int? seed = null, uint flags = 0, string title = null)
        {
            var native = new AgesPcgSpawnEntry[entries.Count];
            for (int i = 0; i < entries.Count; i++)
            {
                var e = entries[i];
                var min = e.localBounds.min;
                var max = e.localBounds.max;
                native[i] = new AgesPcgSpawnEntry
                {
                    asset_id = e.assetId,
                    weight = e.weight,
                    category = Text(e.category),
                    local_bounds = new AgesPcgDbox
                    {
                        min = new AgesPcgDvec3 { x = min.x, y = min.y, z = min.z },
                        max = new AgesPcgDvec3 { x = max.x, y = max.y, z = max.z },
                    },
                };
            }
            settings.entries_offset = Data(native);
            settings.entry_count = (uint)native.Length;
            int packed = packedAttributes?.Count ?? 0;
            var selectors = new uint[packed];
            for (int i = 0; i < packed; i++) selectors[i] = Text(packedAttributes[i]);
            settings.packer_offset = Data(selectors);
            settings.packer_count = (uint)packed;
            return AddNode(kind, settings, seed, flags, title);
        }

        public int AddMeshSpawner(params SpawnEntry[] entries) =>
            AddSpawner(AgesPcgNodesH.AGES_PCG_NODE_MESH_SPAWNER, entries, NodeDefaults.Spawner());

        public int AddPrefabSpawner(params SpawnEntry[] entries) =>
            AddSpawner(AgesPcgNodesH.AGES_PCG_NODE_PREFAB_SPAWNER, entries, NodeDefaults.Spawner());

        // ---- parameters and radii ------------------------------------------------

        /// <summary>A graph parameter. `value` is the default in the attribute type's output layout.</summary>
        public void AddParameterRaw<T>(string name, int type, in T value) where T : unmanaged
        {
            var one = stackalloc T[1];
            one[0] = value;
            _params.Add(new AgesPcgParamDef
            {
                name_id = AgesCore.NameId(name),
                type = type,
                default_offset = Data(new ReadOnlySpan<T>(one, 1)),
            });
        }

        public void AddParameter(string name, float value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_F32, value);
        public void AddParameter(string name, double value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_F64, value);
        public void AddParameter(string name, int value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_I32, value);
        public void AddParameter(string name, bool value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_BOOL, value ? 1u : 0u);
        public void AddParameter(string name, Vector3 value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_VEC3,
            new AgesPcgDvec3 { x = value.x, y = value.y, z = value.z });
        public void AddParameter(string name, string value) => AddParameterRaw(name, AgesPcgH.AGES_PCG_ATTR_STRING, Text(value ?? ""));

        /// <summary>Runtime generation radii (Unity units) for one grid size in metres (0 = unbounded).</summary>
        public void AddGridRadius(uint gridMetres, double generation, double cleanup) =>
            _radii.Add(new AgesPcgGridRadius { grid_m = gridMetres, generation_radius = generation, cleanup_radius = cleanup });

        // ---- output --------------------------------------------------------------

        public byte[] Build()
        {
            if (Input < 0 || Output < 0) throw new InvalidOperationException("a graph needs an INPUT and an OUTPUT node");

            var settings = new List<byte>(_data);
            var nodes = new AgesPcgNodeDef[_nodes.Count];
            var pins = new List<AgesPcgPinDef>();
            var pinBegin = new int[_nodes.Count];
            for (int i = 0; i < _nodes.Count; i++)
            {
                var n = _nodes[i];
                Pad(settings);
                var def = new AgesPcgNodeDef
                {
                    kind = (uint)n.kind,
                    kind_version = n.version,
                    settings_offset = (ulong)settings.Count,
                    settings_size = (uint)n.settings.Length,
                    flags = n.flags,
                    seed = n.seed,
                    grid_m = n.gridM,
                    pin_begin = (uint)pins.Count,
                    pin_count = (uint)n.pins.Count,
                    title = n.title == null ? AgesPcgH.AGES_PCG_NONE : Text(n.title),
                };
                def.uid[0] = n.uid.x;
                def.uid[1] = n.uid.y;
                def.uid[2] = n.uid.z;
                def.uid[3] = n.uid.w;
                nodes[i] = def;
                settings.AddRange(n.settings);
                pinBegin[i] = pins.Count;
                pins.AddRange(n.pins);
            }
            var edges = new AgesPcgEdgeDef[_edges.Count];
            for (int i = 0; i < edges.Length; i++)
            {
                var e = _edges[i];
                edges[i] = new AgesPcgEdgeDef
                {
                    from_pin = (uint)(pinBegin[e.fromNode] + e.fromPin),
                    to_pin = (uint)(pinBegin[e.toNode] + e.toPin),
                };
            }

            var header = new AgesPcgGraphHeader
            {
                magic = AgesPcgGraphH.AGES_PCG_GRAPH_MAGIC,
                version = AgesPcgGraphH.AGES_PCG_GRAPH_VERSION,
                header_size = (uint)sizeof(AgesPcgGraphHeader),
                flags = Flags,
                node_count = (uint)nodes.Length,
                pin_count = (uint)pins.Count,
                edge_count = (uint)edges.Length,
                param_count = (uint)_params.Count,
                radius_count = (uint)_radii.Count,
                input_node = (uint)Input,
                output_node = (uint)Output,
                default_grid_m = DefaultGrid,
                settings_size = (ulong)settings.Count,
                strings_size = (ulong)_strings.Count,
                name = _name,
            };
            header.graph_uid[0] = GraphUid.x;
            header.graph_uid[1] = GraphUid.y;
            header.graph_uid[2] = GraphUid.z;
            header.graph_uid[3] = GraphUid.w;

            var blob = new List<byte>(new byte[sizeof(AgesPcgGraphHeader)]);
            Section(blob, nodes);
            Section(blob, pins.ToArray());
            Section(blob, edges);
            Section(blob, _params.ToArray());
            Section(blob, _radii.ToArray());
            Section(blob, settings.ToArray());
            Section(blob, _strings.ToArray());
            header.total_size = (ulong)blob.Count;
            var result = blob.ToArray();
            fixed (byte* p = result) *(AgesPcgGraphHeader*)p = header;
            return result;
        }

        static void Pad(List<byte> bytes)
        {
            while ((bytes.Count & 7) != 0) bytes.Add(0);
        }

        static void Append(List<byte> bytes, void* data, long size)
        {
            var p = (byte*)data;
            for (long i = 0; i < size; i++) bytes.Add(p[i]);
        }

        static void Section<T>(List<byte> blob, T[] items) where T : unmanaged
        {
            Pad(blob);
            fixed (T* p = items) Append(blob, p, (long)items.Length * sizeof(T));
        }
    }
}
