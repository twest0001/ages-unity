// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor
{
    /// <summary>
    /// Cooks a wind species when it, or the prefab or mesh it is made from, is imported or saved, so nobody has to press
    /// Cook after each change. A species whose cook matches its inputs is left alone. Cook On Import turns it off.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class WindCookOnImport : AssetPostprocessor
    {
        static bool s_Queued;
        static readonly Dictionary<string, string> s_Failed = new Dictionary<string, string>();

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (imported.Length == 0 || s_Queued) return;
            if (imported.All(p => p.EndsWith(".cs") || p.EndsWith(".meta") || p.EndsWith(".compute") || p.EndsWith(".shader"))) return;
            s_Queued = true;
            EditorApplication.delayCall += CookStale;
        }

        static void CookStale()
        {
            s_Queued = false;
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(WindSpecies)))
                CookIfNeeded(AssetDatabase.LoadAssetAtPath<WindSpecies>(AssetDatabase.GUIDToAssetPath(guid)));
        }

        /// <summary>Cooks the species when it asks for it and is stale. Returns true when it cooked.</summary>
        public static bool CookIfNeeded(WindSpecies species)
        {
            if (species == null || !species.cookOnImport || !WindSpeciesCooker.IsStale(species)) return false;
            string key = AssetDatabase.GetAssetPath(species);
            string hash = WindSpeciesCooker.SourceHash(species);
            if (s_Failed.TryGetValue(key, out var failed) && failed == hash) return false;
            if (WindSpeciesCooker.Cook(species)) { s_Failed.Remove(key); return true; }
            s_Failed[key] = hash;
            return false;
        }
    }
}
