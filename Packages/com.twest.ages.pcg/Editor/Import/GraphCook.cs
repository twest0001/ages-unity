// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Unity.GraphToolkit.Editor;
using Unity.Mathematics;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>What a node's <see cref="PcgNode.Write"/> uses to put its settings into the blob.</summary>
    internal sealed class GraphCook
    {
        public readonly GraphBlobBuilder Builder;
        public readonly CookResult Result;
        /// <summary>Blob index and node being written.</summary>
        public int Index;
        public PcgNode Node;

        public GraphCook(GraphBlobBuilder builder, CookResult result)
        {
            Builder = builder;
            Result = result;
        }

        public void Error(string message) => Add(true, message);
        public void Warning(string message) => Add(false, message);

        void Add(bool error, string message) => Result.Issues.Add(new CookIssue
        {
            Error = error,
            Message = message,
            Node = Node,
            NodeId = Node != null ? Node.ID : default,
        });

        /// <summary>
        /// An option's value; a constant node wired to the setting's override pin wins,
        /// so it works without a run-time parameter.
        /// </summary>
        public T Value<T>(PcgNode node, string option)
        {
            var port = node.GetInputPortByName(PcgNode.OverridePrefix + option);
            if (port != null && port.IsConnected && port.FirstConnectedPort.GetNode() is IConstantNode constant &&
                constant.TryGetValue(out T fixedValue))
                return fixedValue;
            return node.Get<T>(option);
        }

        public float Float(PcgNode node, string option) => Value<float>(node, option);

        public double Double(PcgNode node, string option) => Typed(Value<float>(node, option));
        public int Int(PcgNode node, string option) => Value<int>(node, option);
        public uint Flag(PcgNode node, string option) => Value<bool>(node, option) ? 1u : 0u;

        public AgesPcgDvec3 Dvec3(PcgNode node, string option) => Dvec(Value<Vector3>(node, option));

        public static AgesPcgDvec3 Dvec(Vector3 v) => new AgesPcgDvec3 { x = Typed(v.x), y = Typed(v.y), z = Typed(v.z) };

        /// <summary>
        /// A float field as the decimal its author typed: 0.8 reaches a double setting as 0.8,
        /// as it would from code, and not as 0.800000011920929.
        /// </summary>
        public static double Typed(float v) =>
            double.Parse(v.ToString("R", CultureInfo.InvariantCulture), CultureInfo.InvariantCulture);

        /// <summary>A selector's string offset, or AGES_PCG_NONE for the node's default.</summary>
        public uint Selector(PcgNode node, string option)
        {
            string text = Value<string>(node, option);
            if (string.IsNullOrEmpty(text)) return AgesPcgH.AGES_PCG_NONE;
            string error = SelectorSyntax.Error(text);
            if (error != null) Error($"{option.Replace('_', ' ')} \"{text}\": {error}.");
            return Builder.Text(text);
        }

        /// <summary>A name id; 0 for an empty name (the library's default).</summary>
        public uint Name(PcgNode node, string option) => NameId(Value<string>(node, option));

        public uint NameId(string text)
        {
            if (string.IsNullOrEmpty(text)) return 0;
            Result.Names.Add(text);
            return AgesCore.NameId(text);
        }

        public uint Text(PcgNode node, string option) => Builder.Text(Value<string>(node, option) ?? "");

        public AgesPcgDtransform Transform(PcgNode node, string option)
        {
            var euler = Value<Vector3>(node, option + "_rotation");
            var q = Quaternion.Euler(euler.x, euler.y, euler.z);
            return new AgesPcgDtransform
            {
                rot = new AgesPcgDquat { x = q.x, y = q.y, z = q.z, w = q.w },
                pos = Dvec(Value<Vector3>(node, option + "_position")),
                scale = Dvec(Value<Vector3>(node, option + "_scale")),
            };
        }

        public void Settings<T>(PcgNode node, in T settings) where T : unmanaged => Builder.SetSettings(Index, settings);

        // ---- assets ------------------------------------------------------------------

        static string AssetKey(UnityEngine.Object asset)
        {
            if (AssetDatabase.TryGetGUIDAndLocalFileIdentifier(asset, out string guid, out long local))
                return guid + ":" + local;
            return asset.name;
        }

        static ulong Hash(string text)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in text) h = unchecked((h ^ c) * 1099511628211UL);
            return h == 0 || h == ulong.MaxValue ? 1 : h;
        }

        void DependOn(UnityEngine.Object asset)
        {
            string path = AssetDatabase.GetAssetPath(asset);
            // Built-in assets ("Library/...", "Resources/...") cannot be import dependencies.
            if (path.StartsWith("Assets/") || path.StartsWith("Packages/")) Result.Dependencies.Add(path);
        }

        /// <summary>The asset id of a mesh with its materials; equal pairs share one entry.</summary>
        public ulong Mesh(Mesh mesh, Material[] materials)
        {
            materials = (materials ?? Array.Empty<Material>()).Where(m => m != null).ToArray();
            ulong id = Hash("mesh " + AssetKey(mesh) + " " + string.Join(",", materials.Select(AssetKey)));
            if (Result.Meshes.All(m => m.assetId != id))
            {
                DependOn(mesh);
                foreach (var material in materials) DependOn(material);
                Result.Meshes.Add(new ProceduralGraphAsset.MeshEntry
                {
                    assetId = id,
                    mesh = mesh,
                    materials = materials,
                    localBounds = mesh.bounds,
                });
            }
            return id;
        }

        public ulong Prefab(GameObject prefab)
        {
            ulong id = Hash("prefab " + AssetKey(prefab));
            if (Result.Prefabs.All(p => p.assetId != id))
            {
                DependOn(prefab);
                Result.Prefabs.Add(new ProceduralGraphAsset.PrefabEntry { assetId = id, prefab = prefab });
            }
            return id;
        }

        /// <summary>Bounds of a prefab's meshes in its root's space, for "apply bounds to points".</summary>
        public static Bounds PrefabBounds(GameObject prefab)
        {
            var bounds = new Bounds();
            bool any = false;
            var toRoot = prefab.transform.worldToLocalMatrix;
            foreach (var filter in prefab.GetComponentsInChildren<MeshFilter>())
            {
                if (filter.sharedMesh == null) continue;
                var local = filter.sharedMesh.bounds;
                var m = toRoot * filter.transform.localToWorldMatrix;
                for (int corner = 0; corner < 8; corner++)
                {
                    var p = local.center + Vector3.Scale(local.extents, new Vector3(
                        (corner & 1) != 0 ? 1 : -1, (corner & 2) != 0 ? 1 : -1, (corner & 4) != 0 ? 1 : -1));
                    p = m.MultiplyPoint3x4(p);
                    if (any) bounds.Encapsulate(p);
                    else bounds = new Bounds(p, Vector3.zero);
                    any = true;
                }
            }
            return bounds;
        }
    }
}
