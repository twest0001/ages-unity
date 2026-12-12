// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gameplay
{
    /// <summary>
    /// Gives a GameObject an entity id that targeting and interactions can name.
    /// A query finds it from any of its colliders.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Gameplay/Targetable")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.gplay/Editor/Icons/AgesGplayComponent.png")]
    public class AgesTargetable : MonoBehaviour
    {
        [Tooltip("Gameplay tags, matched by the class filters of a targeting preset. At most seven.")]
        public string[] tags = new string[0];

        static ulong s_NextId = 1;
        static readonly Dictionary<ulong, AgesTargetable> s_ById = new Dictionary<ulong, AgesTargetable>();

        public ulong Id { get; private set; }

        public static AgesTargetable Find(ulong id) => s_ById.TryGetValue(id, out var t) ? t : null;

        void OnEnable()
        {
            if (Id == 0) Id = s_NextId++;
            s_ById[Id] = this;
        }

        void OnDisable() => s_ById.Remove(Id);

        public unsafe AgesTagSet TagSet()
        {
            var set = new AgesTagSet();
            for (int i = 0; i < tags.Length && set.count < 7; i++)
            {
                if (string.IsNullOrEmpty(tags[i])) continue;
                set.ids[set.count] = AgesCore.TagId(tags[i]);
                set.count++;
            }
            return set;
        }
    }
}
