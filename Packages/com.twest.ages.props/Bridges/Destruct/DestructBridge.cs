// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Destruct;
using UnityEngine;

namespace Ages.Props.Bridges
{
    /// <summary>Lets a breakable prop break into pieces with AGES Destruction. Present only when that package is installed.</summary>
    static class DestructBridge
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install()
        {
            PropBreakBridge.Prepare = Prepare;
            PropBreakBridge.Break = Break;
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void InstallInEditor() => Install();
#endif

        static bool Prepare(PropBreakable prop)
        {
            if (!(prop.destructionCollection is DestructCollectionAsset collection)) return false;
            var d = prop.GetComponent<AgesDestructible>();
            if (d == null)
            {
                d = prop.gameObject.AddComponent<AgesDestructible>();
            }
            d.collection = collection;
            d.anchored = true;
            d.ignoreImpacts = true;
            return true;
        }

        static bool Break(PropBreakable prop, Vector3 point, float force)
        {
            var d = prop.GetComponent<AgesDestructible>();
            if (d == null || d.World == null || !d.World.IsBuilt) return false;
            d.World.ApplyStrain(point, 2f, Mathf.Max(force, 1f) * 100f);
            return true;
        }
    }
}
