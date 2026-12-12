// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Entities;
using UnityEngine;

namespace Ages.Replay.Entities
{
    /// <summary>What to record for one ghost type.</summary>
    [Serializable]
    public sealed class GhostReplayEntry
    {
        [Tooltip("Name of the ghost type, shown in the list.")]
        public string name;
        [Tooltip("The ghost prefab; its asset GUID is the ghost type.")]
        public GameObject prefab;
        [Tooltip("Fold of the ghost type hash. Filled from the prefab.")]
        public ulong classKey;
        [Tooltip("Assembly-qualified names of the components to record as bytes.")]
        public List<string> components = new List<string>();
    }

    /// <summary>Per ghost type, the components a ghost recording keeps besides the transform.</summary>
    [CreateAssetMenu(menuName = "AGES/Replay/Ghost Replay Config", fileName = "GhostReplayConfig")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplaySettings.png")]
    [HelpURL(ReplayDocs.Url)]
    [Ages.EditorKit.AgesDefaultAsset("Replay")]
    public sealed class GhostReplayConfig : ScriptableObject
    {
        public const int MaxComponentBytes = 4096;

        [Tooltip("Ghost types to record and the components each one keeps.")]
        public List<GhostReplayEntry> entries = new List<GhostReplayEntry>();

        public GhostReplayEntry Find(ulong classKey)
        {
            foreach (var e in entries)
                if (e != null && e.classKey == classKey) return e;
            return null;
        }

        /// <summary>The replay class key of a ghost type hash.</summary>
        public static ulong Fold(Unity.Entities.Hash128 h) =>
            (h.Value.x | ((ulong)h.Value.y << 32)) ^ (h.Value.z | ((ulong)h.Value.w << 32));

        /// <summary>The channel that holds a component: the type and its stable hash, so a changed layout never matches.</summary>
        public static string ChannelName(Type type) =>
            $"{type.FullName}@{TypeManager.GetTypeInfo(TypeManager.GetTypeIndex(type)).StableTypeHash:x16}";

        /// <summary>Why a component cannot be recorded, or null when it can.</summary>
        public static string Reject(Type type)
        {
            if (type == null) return "type not found";
            if (!type.IsValueType || !typeof(IComponentData).IsAssignableFrom(type)) return "not an unmanaged IComponentData";
            TypeManager.Initialize();
            var index = TypeManager.GetTypeIndex(type);
            if (index == TypeIndex.Null) return "not a registered component";
            var info = TypeManager.GetTypeInfo(index);
            if (info.IsZeroSized) return "a tag has no data";
            if (info.EntityOffsetCount > 0) return "has Entity fields, which mean nothing on playback";
            if (info.HasBlobAssetRefs) return "has blob references";
            if (info.TypeSize > MaxComponentBytes) return $"{info.TypeSize} bytes, more than {MaxComponentBytes}";
            return null;
        }
    }
}
