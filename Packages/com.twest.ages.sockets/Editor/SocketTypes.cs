// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Sockets.Editor
{
    /// <summary>Socket types found in the open scenes and registered by packages, for dropdowns.</summary>
    public static class SocketTypes
    {
        public const string Docs = "Packages/com.twest.ages.sockets/Documentation~/index.md";

        /// <summary>Registered types plus the ones used by sockets in loaded scenes, sorted.</summary>
        public static List<string> Known()
        {
            var set = new HashSet<string>(InteractionSockets.KnownTypes) { "generic" };
            foreach (var s in InteractionSockets.All) if (s != null && !string.IsNullOrEmpty(s.socketType)) set.Add(s.socketType);
            return set.OrderBy(x => x, System.StringComparer.Ordinal).ToList();
        }

        /// <summary>Adds a socket to the object as one Undo step.</summary>
        public static InteractionSocket Add(GameObject go, string type)
        {
            var socket = Undo.AddComponent<InteractionSocket>(go);
            socket.socketType = string.IsNullOrEmpty(type) ? "generic" : type;
            EditorUtility.SetDirty(socket);
            return socket;
        }
    }
}
