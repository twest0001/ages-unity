// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.Anim;
using Ages.Anim.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>
    /// Tells the AGES cook pipeline how to cook a Ragdoll asset and when it is
    /// stale. Without this the pipeline marks the asset as having no cooker.
    /// </summary>
    [InitializeOnLoad]
    static class PhysAnimCooker
    {
        static PhysAnimCooker()
        {
            AgesCooker.RegisterCooker(typeof(AgesRagdollAsset), a => RagdollIssues.Cook((AgesRagdollAsset)a));
            AgesCooker.CustomInputHash += InputHash;
        }

        static string InputHash(AgesCookedAsset asset)
        {
            if (!(asset is AgesRagdollAsset r)) return null;
            // Authoring fields only: the cooked fields would change the hash they are part of.
            var text = new StringBuilder().Append(r.skeleton ? r.skeleton.ContentHash : 0);
            foreach (var b in r.bodies) text.Append(JsonUtility.ToJson(b));
            foreach (var j in r.joints) text.Append(JsonUtility.ToJson(j));
            foreach (var c in r.controls) text.Append(JsonUtility.ToJson(c));
            foreach (var p in r.profiles) text.Append(JsonUtility.ToJson(p));
            foreach (var d in r.disabledPairs) text.Append(JsonUtility.ToJson(d));
            return AgesCookedAsset.IdFromString(text.ToString()).ToString("x16");
        }
    }
}
