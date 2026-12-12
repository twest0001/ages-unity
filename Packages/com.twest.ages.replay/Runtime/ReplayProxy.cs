// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// Marks an object instantiated by a ReplayPlayer and says which recorded object it
    /// stands for. Added by the player; generated proxy prefabs also carry it.
    /// </summary>
    [AddComponentMenu("")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayProxy.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayProxy : MonoBehaviour
    {
        public ulong Key { get; private set; }
        public ulong ParentKey { get; private set; }
        public ulong ClassKey { get; private set; }
        public string ClassName { get; private set; }
        public uint Owner { get; private set; }
        public uint Slot { get; private set; }

        internal ReplayPlayer Player;
        /// <summary>The player that owns this proxy; null before the first bind.</summary>
        public ReplayPlayer PlayedBy => Player;
        internal GameObject Prefab;
        internal IReplayChannelReceiver[] Receivers;

        internal void Bind(ReplayPlayer player, in AgesReplayChange change, ulong classKey, string className)
        {
            Player = player;
            Key = change.key;
            ParentKey = change.parent_key;
            Owner = change.owner;
            Slot = change.slot;
            ClassKey = classKey;
            ClassName = className;
            if (Receivers == null) Receivers = GetComponents<IReplayChannelReceiver>();
        }
    }
}
