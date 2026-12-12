// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reads tet meshes from TetGen .node/.ele and Gmsh 2.2 ASCII .msh files (our own parsers).
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Flesh.Editor
{
    /// <summary>
    /// Imports a tet mesh as an uncooked FleshAsset (positions and tetrahedra in metres). Give it to
    /// the Flesh Builder to add weights and a render mesh.
    /// </summary>
    [ScriptedImporter(1, new[] { "node", "msh" })]
    sealed class FleshTetImporter : ScriptedImporter
    {
        [Tooltip("Multiplies every coordinate: 0.01 for a file in centimetres.")]
        public float scale = 1f;

        public override void OnImportAsset(AssetImportContext context)
        {
            var asset = ScriptableObject.CreateInstance<FleshAsset>();
            try
            {
                Vector3[] positions;
                int[] tets;
                if (context.assetPath.EndsWith(".msh", StringComparison.OrdinalIgnoreCase))
                    ReadMsh(context.assetPath, out positions, out tets);
                else
                {
                    string ele = Path.ChangeExtension(context.assetPath, ".ele");
                    context.DependsOnSourceAsset(ele);
                    ReadTetGen(context.assetPath, ele, out positions, out tets);
                }
                for (int i = 0; i < positions.Length; i++) positions[i] *= scale;
                asset.positions = positions;
                asset.tets = tets;
            }
            catch (Exception e) // a malformed file: the asset stays empty and says why
            {
                context.LogImportError($"{context.assetPath}: {e.Message}");
            }
            context.AddObjectToAsset("flesh", asset);
            context.SetMainObject(asset);
        }

        /// <summary>The non-empty, non-comment lines of a file, split on white space.</summary>
        static IEnumerable<string[]> Rows(string path)
        {
            foreach (var line in File.ReadLines(path))
            {
                int hash = line.IndexOf('#');
                var parts = (hash < 0 ? line : line.Substring(0, hash))
                    .Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length > 0) yield return parts;
            }
        }

        static float F(string s) => float.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
        static int I(string s) => int.Parse(s, NumberStyles.Integer, CultureInfo.InvariantCulture);

        static int Count(string s, uint limit)
        {
            int n = I(s);
            if (n <= 0 || n > limit) throw new InvalidDataException($"count {n} is out of range");
            return n;
        }

        static void ReadTetGen(string nodePath, string elePath, out Vector3[] positions, out int[] tets)
        {
            // Rows carry their own number, which starts at 0 or 1.
            var index = new Dictionary<int, int>();
            using (var rows = Rows(nodePath).GetEnumerator())
            {
                var header = Next(rows);
                positions = new Vector3[Count(header[0], AgesFleshH.AGES_FLESH_MAX_VERTICES)];
                for (int i = 0; i < positions.Length; i++)
                {
                    var r = Next(rows);
                    index[I(r[0])] = i;
                    positions[i] = new Vector3(F(r[1]), F(r[2]), F(r[3]));
                }
            }
            using (var rows = Rows(elePath).GetEnumerator())
            {
                var header = Next(rows);
                tets = new int[Count(header[0], AgesFleshH.AGES_FLESH_MAX_TETS) * 4];
                for (int t = 0; t < tets.Length; t += 4)
                {
                    var r = Next(rows);
                    for (int k = 0; k < 4; k++) tets[t + k] = index[I(r[k + 1])];
                }
            }
        }

        static void ReadMsh(string path, out Vector3[] positions, out int[] tets)
        {
            var index = new Dictionary<int, int>();
            var points = new List<Vector3>();
            var elements = new List<int>();
            using (var rows = Rows(path).GetEnumerator())
            {
                while (rows.MoveNext())
                {
                    switch (rows.Current[0])
                    {
                        case "$MeshFormat":
                            var format = Next(rows);
                            if (!format[0].StartsWith("2.") || format[1] != "0")
                                throw new InvalidDataException("only Gmsh 2.x ASCII files are read (export as version 2.2)");
                            break;
                        case "$Nodes":
                        {
                            int n = Count(Next(rows)[0], AgesFleshH.AGES_FLESH_MAX_VERTICES);
                            for (int i = 0; i < n; i++)
                            {
                                var r = Next(rows);
                                index[I(r[0])] = points.Count;
                                points.Add(new Vector3(F(r[1]), F(r[2]), F(r[3])));
                            }
                            break;
                        }
                        case "$Elements":
                        {
                            int n = Count(Next(rows)[0], 8 * AgesFleshH.AGES_FLESH_MAX_TETS);
                            for (int i = 0; i < n; i++)
                            {
                                var r = Next(rows);
                                if (I(r[1]) != 4) continue; // 4 = four-node tetrahedron
                                int first = 3 + I(r[2]);
                                for (int k = 0; k < 4; k++) elements.Add(index[I(r[first + k])]);
                            }
                            break;
                        }
                    }
                }
            }
            if (elements.Count == 0) throw new InvalidDataException("the file has no tetrahedra");
            positions = points.ToArray();
            tets = elements.ToArray();
        }

        static string[] Next(IEnumerator<string[]> rows)
        {
            if (!rows.MoveNext()) throw new InvalidDataException("the file ends early");
            return rows.Current;
        }
    }
}
