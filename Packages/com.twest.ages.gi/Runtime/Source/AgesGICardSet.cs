// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>
    /// The capture boxes ("cards") of one mesh, baked by ages_gi's cards_build. The
    /// records are mesh-space ages_gi_card, stored as bytes with the mesh hash they
    /// were built from.
    /// </summary>
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [CreateAssetMenu(menuName = "AGES/Dynamic Global Illumination/Card Set", fileName = "GI Cards")]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiAsset.png")]
    public sealed unsafe class AgesGICardSet : ScriptableObject
    {
        [Tooltip("The mesh the cards are built from.")] public Mesh mesh;
        [Tooltip("Most cards the mesh is divided into; more cards fit complex shapes better but cost more.")]
        [Range(1, 32)] public int maxCards = 12;
        [Tooltip("Triangles count for both facing directions (foliage, cloth).")] public bool twoSided;
        [Tooltip("Ignore clusters with less facing area than this (square meters).")] [Min(0)] public float minArea;

        [SerializeField, HideInInspector] byte[] cards = Array.Empty<byte>();
        [SerializeField, HideInInspector] Hash128 meshHash;

        public int CardCount => cards.Length / sizeof(AgesGiCard);

        /// <summary>Changes whenever the cards are rebuilt, so instances re-register.</summary>
        public int Version { get; private set; }

        public bool IsStale => mesh != null && (cards.Length == 0 || meshHash != HashOf(mesh));

        public AgesGiCard[] Cards()
        {
            var result = new AgesGiCard[CardCount];
            fixed (AgesGiCard* dst = result)
            fixed (byte* src = cards)
                Buffer.MemoryCopy(src, dst, cards.Length, result.Length * sizeof(AgesGiCard));
            return result;
        }

        /// <summary>Rebuilds the cards from <see cref="mesh"/>. False with a reason on failure.</summary>
        public bool Bake(out string error)
        {
            if (mesh == null) { error = "No mesh assigned."; return false; }
            if (!TryBuild(mesh, maxCards, twoSided, minArea, out var built, out error)) return false;
            cards = new byte[built.Length * sizeof(AgesGiCard)];
            fixed (AgesGiCard* src = built)
            fixed (byte* dst = cards)
                Buffer.MemoryCopy(src, dst, cards.Length, cards.Length);
            meshHash = HashOf(mesh);
            Version++;
            return true;
        }

        public static Hash128 HashOf(Mesh mesh)
        {
            var hash = new Hash128();
            var vertices = new List<Vector3>();
            mesh.GetVertices(vertices);
            hash.Append(vertices);
            hash.Append(Triangles(mesh));
            return hash;
        }

        static int[] Triangles(Mesh mesh)
        {
            var all = new List<int>();
            var part = new List<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                mesh.GetTriangles(part, s);
                all.AddRange(part);
            }
            return all.ToArray();
        }

        /// <summary>Runs cards_build on a mesh. Player builds need the mesh readable.</summary>
        public static bool TryBuild(Mesh mesh, int maxCards, bool twoSided, float minArea,
                                    out AgesGiCard[] cards, out string error)
        {
            cards = Array.Empty<AgesGiCard>();
            if (!Application.isEditor && !mesh.isReadable)
            {
                error = $"Mesh '{mesh.name}' is not readable; bake a card set in the editor.";
                return false;
            }
            if (!GiSystem.TryOpen()) { error = GiSystem.Error; return false; }

            Vector3[] positions = mesh.vertices;
            int[] indices = Triangles(mesh);
            if (positions.Length == 0 || indices.Length == 0) { error = $"Mesh '{mesh.name}' has no triangles."; return false; }

            var desc = new AgesGiCardBuildDesc
            {
                size = (uint)sizeof(AgesGiCardBuildDesc),
                version = AgesGiH.AGES_GI_CARD_BUILD_VERSION,
                max_cards = (uint)Mathf.Clamp(maxCards, 1, 32),
                two_sided = twoSided ? 1u : 0u,
                min_area = minArea,
            };
            var output = new AgesGiCard[32];
            uint count = 0;
            int result;
            fixed (Vector3* p = positions)
            fixed (int* i = indices)
            fixed (AgesGiCard* o = output)
            {
                var positionView = new AgesCview { data = p, count = (ulong)positions.Length, stride = (uint)sizeof(Vector3) };
                var indexView = new AgesCview { data = i, count = (ulong)indices.Length, stride = sizeof(int) };
                var outputView = new AgesView { data = o, count = (ulong)output.Length, stride = (uint)sizeof(AgesGiCard) };
                result = GiSystem.Handle.Api.cards_build(GiSystem.Handle.Context, &desc, &positionView, &indexView,
                                                         &outputView, &count);
            }
            if (result != AgesAbiH.AGES_OK)
            {
                error = $"cards_build failed: {AgesCore.ResultName(result)}";
                return false;
            }
            cards = new AgesGiCard[count];
            Array.Copy(output, cards, (int)count);
            error = null;
            return true;
        }
    }
}
