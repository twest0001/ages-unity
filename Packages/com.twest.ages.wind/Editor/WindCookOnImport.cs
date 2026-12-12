// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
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
        /// <summary>One look at the species after imports stop, then one cook per stale species, a few milliseconds per update.</summary>
        public static readonly AgesWorkQueue Queue = new AgesWorkQueue("Cook wind species");
        static readonly Dictionary<string, string> s_Failed = new Dictionary<string, string>();

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            if (imported.Length == 0) return;
            if (imported.All(p => p.EndsWith(".cs") || p.EndsWith(".meta") || p.EndsWith(".compute") || p.EndsWith(".shader"))) return;
            Queue.Add("find", FindStale); // repeated imports share this one item
        }

        [InitializeOnLoadMethod]
        static void RegisterBuilder() => AgesBackground.RegisterBuilder("Wind species", () =>
        {
            int n = 0;
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(WindSpecies)))
                if (CookIfNeeded(AssetDatabase.LoadAssetAtPath<WindSpecies>(AssetDatabase.GUIDToAssetPath(guid)))) n++;
            return n;
        });

        static void FindStale()
        {
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(WindSpecies)))
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                Queue.Add(path, () => CookIfNeeded(AssetDatabase.LoadAssetAtPath<WindSpecies>(path)));
            }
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
