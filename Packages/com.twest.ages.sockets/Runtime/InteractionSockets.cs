// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Sockets
{
    /// <summary>Finds sockets in the loaded scenes and keeps the list of known socket types.</summary>
    public static class InteractionSockets
    {
        static readonly List<InteractionSocket> s_All = new List<InteractionSocket>();
        static readonly Dictionary<string, Color> s_Types = new Dictionary<string, Color>(StringComparer.Ordinal);

        /// <summary>Every enabled socket.</summary>
        public static IReadOnlyList<InteractionSocket> All => s_All;

        /// <summary>The socket types packages have announced, with their gizmo colors.</summary>
        public static IReadOnlyCollection<string> KnownTypes => s_Types.Keys;

        /// <summary>Announces a socket type so the inspector can offer it. Safe to call again.</summary>
        public static void RegisterType(string socketType, Color color)
        {
            if (!string.IsNullOrEmpty(socketType)) s_Types[socketType] = color;
        }

        /// <summary>Gizmo color of a type; grey for an unknown one.</summary>
        public static Color ColorOf(string socketType) =>
            socketType != null && s_Types.TryGetValue(socketType, out var c) ? c : new Color(0.7f, 0.7f, 0.7f, 1f);

        internal static void Register(InteractionSocket s) { if (!s_All.Contains(s)) s_All.Add(s); }
        internal static void Unregister(InteractionSocket s) => s_All.Remove(s);

        /// <summary>Nearest socket of the type within the radius that has room and accepts the item tag; null when none.</summary>
        public static InteractionSocket FindNearest(string socketType, Vector3 position, float radius, string itemTag = null, bool needRoom = true)
        {
            InteractionSocket best = null;
            float bestSqr = radius * radius;
            foreach (var s in s_All)
            {
                if (s == null || s.socketType != socketType) continue;
                if (needRoom && !s.HasRoom) continue;
                if (!s.Accepts(itemTag)) continue;
                float d = (s.transform.position - position).sqrMagnitude;
                if (d <= bestSqr) { bestSqr = d; best = s; }
            }
            return best;
        }

        /// <summary>Every socket of the type within the radius (any type when socketType is null), nearest first.</summary>
        public static List<InteractionSocket> FindAll(string socketType, Vector3 position, float radius, bool needRoom = false)
        {
            var found = new List<InteractionSocket>();
            float r2 = radius * radius;
            foreach (var s in s_All)
            {
                if (s == null) continue;
                if (socketType != null && s.socketType != socketType) continue;
                if (needRoom && !s.HasRoom) continue;
                if ((s.transform.position - position).sqrMagnitude <= r2) found.Add(s);
            }
            found.Sort((a, b) => (a.transform.position - position).sqrMagnitude.CompareTo((b.transform.position - position).sqrMagnitude));
            return found;
        }

        /// <summary>Sockets under a root, including inactive ones (for tools that work before play).</summary>
        public static InteractionSocket[] In(GameObject root) => root.GetComponentsInChildren<InteractionSocket>(true);
    }
}
