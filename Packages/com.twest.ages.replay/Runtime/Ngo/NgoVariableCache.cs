// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Replay.Ngo
{
    /// <summary>The NetworkVariable fields of each NetworkBehaviour type, found once per type.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // reflection cache
    public static class NgoVariableCache
    {
        static readonly Dictionary<Type, FieldInfo[]> s_Fields = new Dictionary<Type, FieldInfo[]>();
        static readonly FieldInfo[] s_None = Array.Empty<FieldInfo>();

        /// <summary>Fields in a stable order: base types first, then declaration order.</summary>
        public static FieldInfo[] FieldsOf(Type behaviour)
        {
            if (s_Fields.TryGetValue(behaviour, out var cached)) return cached;
            var chain = new List<Type>();
            for (var t = behaviour; t != null && t != typeof(NetworkBehaviour); t = t.BaseType) chain.Add(t);
            chain.Reverse();
            var fields = new List<FieldInfo>();
            foreach (var t in chain)
            {
                // NGO's own components keep their wire state private to the package.
                if (t.Assembly == typeof(NetworkBehaviour).Assembly) continue;
                fields.AddRange(t.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly)
                    .Where(f => typeof(NetworkVariableBase).IsAssignableFrom(f.FieldType) && !f.IsDefined(typeof(ReplayIgnoreAttribute), true))
                    .OrderBy(f => f.MetadataToken));
            }
            var result = fields.Count == 0 ? s_None : fields.ToArray();
            s_Fields[behaviour] = result;
            return result;
        }

        /// <summary>The behaviours of one network object that have something to record, in channel order.</summary>
        public static List<NetworkBehaviour> RecordedBehaviours(GameObject root)
        {
            var result = new List<NetworkBehaviour>();
            var own = root.GetComponent<NetworkObject>();
            foreach (var b in root.GetComponentsInChildren<NetworkBehaviour>(true))
            {
                if (b == null || FieldsOf(b.GetType()).Length == 0) continue;
                if (own != null && b.GetComponentInParent<NetworkObject>(true) != own) continue; // a nested network object's
                result.Add(b);
            }
            return result;
        }

        public static string ChannelName(Type behaviour, int index) => $"{behaviour.Name}#{index}";

        /// <summary>Channel 0 the transform, then one variable-size channel per behaviour with variables.</summary>
        public static ReplayChannelLayout BuildLayout(GameObject root, int maxVarBytes)
        {
            var layout = new ReplayChannelLayout();
            layout.Add(ReplayChannel.Transform());
            var behaviours = RecordedBehaviours(root);
            for (int i = 0; i < behaviours.Count && layout.Count < AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS; i++)
                layout.Add(ReplayChannel.VarBytes(ChannelName(behaviours[i].GetType(), i), maxVarBytes));
            return layout;
        }
    }
}
