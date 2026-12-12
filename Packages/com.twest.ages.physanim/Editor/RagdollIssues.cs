// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEditor;
using UnityEngine;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>One thing wrong with a ragdoll asset, with a fix where there is one.</summary>
    public sealed class RagdollIssue
    {
        public string message;
        public string fixLabel;
        public Action fix;
    }

    public static class RagdollIssues
    {
        public static List<RagdollIssue> Find(AgesRagdollAsset asset)
        {
            var issues = new List<RagdollIssue>();
            void Add(string message, string fixLabel = null, Action fix = null) =>
                issues.Add(new RagdollIssue { message = message, fixLabel = fixLabel, fix = fix });

            if (asset.skeleton == null)
            {
                Add("No skeleton.");
                return issues;
            }
            var bodies = new Dictionary<string, RagdollBody>();
            foreach (var body in asset.bodies)
            {
                var b = body;
                if (asset.skeleton.FindBone(b.bone) < 0)
                    Add($"Body '{b.bone}': the skeleton has no such bone.", "Remove body", () => asset.bodies.Remove(b));
                else if (!bodies.TryAdd(b.bone, b))
                    Add($"Two bodies on bone '{b.bone}'.", "Remove the second", () => asset.bodies.Remove(b));
                if (b.shapes.Count == 0)
                    Add($"Body '{b.bone}' has no shape.", "Add a capsule", () => b.shapes.Add(new RagdollShape()));
            }
            foreach (var joint in asset.joints)
            {
                var j = joint;
                if (!bodies.ContainsKey(j.bone ?? "") || !bodies.ContainsKey(j.parentBone ?? ""))
                    Add($"Joint {j.parentBone} → {j.bone}: both bones need a body.", "Remove joint", () => asset.joints.Remove(j));
                else if (!IsAncestor(asset.skeleton, j.parentBone, j.bone))
                    Add($"Joint {j.parentBone} → {j.bone}: the parent is not an ancestor.", "Remove joint",
                        () => asset.joints.Remove(j));
                else
                {
                    float a = bodies[j.bone].mass, b = bodies[j.parentBone].mass;
                    if (a > 0 && b > 0 && (a > 20 * b || b > 20 * a))
                        Add($"Joint {j.parentBone} → {j.bone}: mass ratio above 20:1.", "Even out the lighter body",
                            () =>
                            {
                                var light = a < b ? bodies[j.bone] : bodies[j.parentBone];
                                light.mass = Mathf.Max(a, b) / 20f;
                            });
                }
            }
            var names = new HashSet<string>();
            foreach (var control in asset.controls)
            {
                var c = control;
                if (!names.Add(c.name ?? "")) Add($"Two controls named '{c.name}'.", "Rename", () => c.name += " 2");
                if (!bodies.ContainsKey(c.bone ?? "") || !string.IsNullOrEmpty(c.parentBone) && !bodies.ContainsKey(c.parentBone))
                    Add($"Control '{c.name}': a bone has no body.", "Remove control", () => asset.controls.Remove(c));
            }
            return issues;
        }

        public static bool IsAncestor(AgesSkeleton skeleton, string ancestor, string child)
        {
            int target = skeleton.FindBone(ancestor);
            int bone = skeleton.FindBone(child);
            if (target < 0 || bone < 0) return false;
            for (int p = skeleton.parents[bone]; p >= 0; p = skeleton.parents[p])
                if (p == target) return true;
            return false;
        }

        /// <summary>Cooks and saves. The asset's id comes from its GUID.</summary>
        public static void Cook(AgesRagdollAsset asset)
        {
            var path = AssetDatabase.GetAssetPath(asset);
            asset.Cook(string.IsNullOrEmpty(path) ? "scene:" + asset.name : AssetDatabase.AssetPathToGUID(path),
                       Ages.Anim.EditorTools.AgesCooker.InputHash(asset));
            EditorUtility.SetDirty(asset);
        }
    }
}
