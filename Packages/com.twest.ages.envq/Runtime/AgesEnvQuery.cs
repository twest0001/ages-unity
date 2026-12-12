// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>
    /// An authored query: options tried in order, each a generator plus tests.
    /// The first option that keeps at least one item gives the result.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Environment Queries/Query", fileName = "Query")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/EnvQuery.png")]
    public sealed class AgesEnvQuery : ScriptableObject
    {
        [Tooltip("Options tried in order; the first one that keeps at least one item gives the result.")]
        public List<EnvqOption> options = new List<EnvqOption>();
        [Tooltip("Cap on the items one run generates. 0 = the library default (4096).")]
        [Min(0)] public int maxItems;

        [SerializeField, HideInInspector] ulong templateId;

        /// <summary>Stable across sessions: a hash of the asset GUID.</summary>
        public ulong TemplateId
        {
            get
            {
                // An asset created in code has no GUID: its name is the best stable key.
                if (templateId == 0) templateId = Hash64(name + "#" + EntityId.ToULong(GetEntityId()));
                return templateId;
            }
        }

        /// <summary>Set when the asset changes, so that it is cooked again.</summary>
        internal bool Dirty { get; set; }

        public bool HasOptions => options.Exists(o => o != null && o.generator != null);

        public CookedTemplate Cook() => TemplateCooker.Cook(name, options, maxItems);

        /// <summary>Call after changing options from code.</summary>
        public void MarkDirty() => Dirty = true;

        void OnValidate()
        {
            Dirty = true;
#if UNITY_EDITOR
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (!string.IsNullOrEmpty(path)) templateId = Hash64(UnityEditor.AssetDatabase.AssetPathToGUID(path));
#endif
        }

        static ulong Hash64(string s)
        {
            ulong h = 14695981039346656037ul;
            foreach (char c in s) h = unchecked((h ^ c) * 1099511628211ul);
            return h == 0 ? 1 : h;
        }
    }
}
