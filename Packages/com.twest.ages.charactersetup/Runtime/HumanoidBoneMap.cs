// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>
    /// The humanoid bones of a character: read from a humanoid Animator when it has an Avatar, or found by name for
    /// rigs that were never set up as humanoid (Mixamo, Biped, Blender, game rigs with left/right suffixes).
    /// </summary>
    public sealed class HumanoidBoneMap
    {
        /// <summary>The bones a ragdoll needs.</summary>
        public static readonly HumanBodyBones[] Core =
        {
            HumanBodyBones.Hips, HumanBodyBones.Spine, HumanBodyBones.Chest, HumanBodyBones.Neck, HumanBodyBones.Head,
            HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.LeftHand,
            HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm, HumanBodyBones.RightHand,
            HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg, HumanBodyBones.LeftFoot,
            HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg, HumanBodyBones.RightFoot,
        };

        /// <summary>Bones without which no ragdoll can be made (neck, chest, hands and feet are optional: a shin or forearm ends at its own tip).</summary>
        public static readonly HumanBodyBones[] Required =
        {
            HumanBodyBones.Hips, HumanBodyBones.Head,
            HumanBodyBones.LeftUpperArm, HumanBodyBones.LeftLowerArm, HumanBodyBones.RightUpperArm, HumanBodyBones.RightLowerArm,
            HumanBodyBones.LeftUpperLeg, HumanBodyBones.LeftLowerLeg,
            HumanBodyBones.RightUpperLeg, HumanBodyBones.RightLowerLeg,
        };

        readonly Dictionary<HumanBodyBones, Transform> _bones = new Dictionary<HumanBodyBones, Transform>();

        /// <summary>True when the bones came from the Animator's Avatar rather than from names.</summary>
        public bool FromAvatar { get; private set; }

        public Transform Get(HumanBodyBones bone) => _bones.TryGetValue(bone, out var t) ? t : null;
        public bool Has(HumanBodyBones bone) => Get(bone) != null;
        public int Count => _bones.Count;

        public void Set(HumanBodyBones bone, Transform t)
        {
            if (t == null) _bones.Remove(bone);
            else _bones[bone] = t;
        }

        /// <summary>The required bones that are missing.</summary>
        public List<HumanBodyBones> Missing()
        {
            var list = new List<HumanBodyBones>();
            foreach (var b in Required) if (!Has(b)) list.Add(b);
            return list;
        }

        public bool IsComplete => Missing().Count == 0;

        /// <summary>A map from a function, for tests and custom rigs.</summary>
        public static HumanoidBoneMap From(Func<HumanBodyBones, Transform> find)
        {
            var map = new HumanoidBoneMap();
            foreach (var b in Core) map.Set(b, find(b));
            return map;
        }

        public static HumanoidBoneMap FromAnimator(Animator animator)
        {
            var map = new HumanoidBoneMap();
            if (animator == null || !animator.isHuman) return map;
            foreach (var b in Core) map.Set(b, animator.GetBoneTransform(b));
            map.FromAvatar = true;
            return map;
        }

        /// <summary>The Avatar's bones when the object has a humanoid Animator, else bones found by name.</summary>
        public static HumanoidBoneMap Auto(GameObject root)
        {
            var animator = root.GetComponentInChildren<Animator>();
            var map = FromAnimator(animator);
            if (map.IsComplete) return map;
            var named = FromNames(root.transform);
            // Names fill what the Avatar lacks.
            foreach (var b in Core) if (!map.Has(b)) map.Set(b, named.Get(b));
            return map;
        }

        // ---- names -----------------------------------------------------------------------------------------------

        /// <summary>Splits a bone name into lower-case words: "mixamorig:LeftUpLeg" gives mixamorig, left, up, leg.</summary>
        internal static List<string> Words(string name)
        {
            var words = new List<string>();
            var sb = new StringBuilder();
            void Flush() { if (sb.Length > 0) { words.Add(sb.ToString().ToLowerInvariant()); sb.Clear(); } }
            for (int i = 0; i < name.Length; i++)
            {
                char c = name[i];
                if (!char.IsLetter(c)) { Flush(); continue; }
                // camelCase boundary: lower followed by upper, and an acronym end such as "LHand"
                if (sb.Length > 0 && char.IsUpper(c) && (char.IsLower(name[i - 1]) ||
                    (i + 1 < name.Length && char.IsLower(name[i + 1]) && char.IsUpper(name[i - 1]) && sb.Length > 0)))
                    Flush();
                sb.Append(c);
            }
            Flush();
            return words;
        }

        enum Side { None, Left, Right }

        static Side SideOf(List<string> words, string raw)
        {
            foreach (var w in words)
            {
                if (w == "left" || w == "l") return Side.Left;
                if (w == "right" || w == "r") return Side.Right;
            }
            string lower = raw.ToLowerInvariant();
            if (lower.StartsWith("l_") || lower.EndsWith("_l") || lower.EndsWith(".l")) return Side.Left;
            if (lower.StartsWith("r_") || lower.EndsWith("_r") || lower.EndsWith(".r")) return Side.Right;
            return Side.None;
        }

        static readonly HashSet<string> s_Ignore = new HashSet<string>
        {
            "twist", "roll", "ik", "end", "nub", "helper", "pole", "target", "ctrl", "control", "jiggle", "skirt", "cloth", "hair",
            "thumb", "index", "middle", "ring", "pinky", "pinkie", "little", "finger", "fingers", "toe", "toes", "ball", "eye", "jaw", "tongue",
            "weapon", "prop", "attach", "socket", "root", "top", "tip",
        };

        enum Part { None, Hips, Spine, Chest, Neck, Head, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot }

        static Part Classify(List<string> w, bool hasLegChild)
        {
            foreach (var x in w) if (s_Ignore.Contains(x)) return Part.None;
            bool Has(string s) => w.Contains(s);
            if (Has("hips") || Has("hip") || Has("pelvis")) return Part.Hips;
            if (Has("head")) return Part.Head;
            if (Has("neck")) return Part.Neck;
            if (Has("chest") || Has("ribs") || Has("torso") || (Has("upper") && Has("body"))) return Part.Chest;
            if (Has("spine") || Has("abdomen") || Has("waist")) return Part.Spine;
            if (Has("shoulder") || Has("clavicle") || Has("collar")) return Part.None;
            if (Has("forearm") || Has("elbow") || Has("lowerarm") || (Has("lower") && Has("arm")) || Has("fore")) return Part.LowerArm;
            if (Has("hand") || Has("wrist") || Has("palm")) return Part.Hand;
            if (Has("upperarm") || Has("uparm") || (Has("upper") && Has("arm")) || (Has("up") && Has("arm"))) return Part.UpperArm;
            if (Has("arm")) return Part.UpperArm; // "LeftArm" in Mixamo is the upper arm
            if (Has("thigh") || Has("upleg") || Has("upperleg") || (Has("up") && Has("leg")) || (Has("upper") && Has("leg"))) return Part.UpperLeg;
            if (Has("calf") || Has("shin") || Has("lowerleg") || Has("knee") || (Has("lower") && Has("leg"))) return Part.LowerLeg;
            if (Has("foot") || Has("ankle")) return Part.Foot;
            if (Has("leg")) return hasLegChild ? Part.UpperLeg : Part.LowerLeg;
            return Part.None;
        }

        /// <summary>Finds the core humanoid bones by name under <paramref name="root"/>.</summary>
        public static HumanoidBoneMap FromNames(Transform root)
        {
            var map = new HumanoidBoneMap();
            var all = root.GetComponentsInChildren<Transform>(true);
            var depth = new Dictionary<Transform, int>();
            foreach (var t in all)
            {
                int d = 0;
                for (var p = t; p != root && p != null; p = p.parent) d++;
                depth[t] = d;
            }
            var found = new Dictionary<(Part, Side), List<Transform>>();
            foreach (var t in all)
            {
                if (t == root) continue;
                // Skinned meshes and other non-bone objects do not count.
                if (t.GetComponent<Renderer>() != null && t.childCount == 0) continue;
                var words = Words(t.name);
                bool legChild = false;
                foreach (Transform c in t.GetComponentsInChildren<Transform>(true))
                    if (c != t && Words(c.name).Contains("leg") && !Words(c.name).Contains("up")) { legChild = true; break; }
                var part = Classify(words, legChild);
                if (part == Part.None) continue;
                var side = SideOf(words, t.name);
                bool sided = part >= Part.UpperArm;
                if (sided && side == Side.None) continue;
                if (!sided) side = Side.None;
                if (!found.TryGetValue((part, side), out var list)) found[(part, side)] = list = new List<Transform>();
                list.Add(t);
            }

            Transform First(Part p, Side s, Transform under = null)
            {
                if (!found.TryGetValue((p, s), out var list)) return null;
                list.Sort((a, b) => depth[a].CompareTo(depth[b]));
                if (under == null) return list[0];
                // A chain bone hangs below the bone before it. Rigs that skin the feet to a separate IK hierarchy
                // ("Foot.L" under the root, not under the shin) are common: then the one at the shin's tip is the foot,
                // and a same-named bone somewhere else is not.
                foreach (var t in list) if (t != under && t.IsChildOf(under)) return t;
                var tip = under;
                while (tip.childCount > 0) tip = tip.GetChild(0);
                float reach = Vector3.Distance(under.position, tip.position);
                if (under.parent != null) reach += Vector3.Distance(under.position, under.parent.position) * 0.25f;
                Transform best = null; float bestDistance = float.MaxValue;
                foreach (var t in list)
                {
                    float d = Vector3.Distance(t.position, tip.position);
                    if (d < bestDistance) { bestDistance = d; best = t; }
                }
                return best != null && bestDistance <= Mathf.Max(0.05f, reach * 0.6f) ? best : null;
            }

            map.Set(HumanBodyBones.Hips, First(Part.Hips, Side.None));
            map.Set(HumanBodyBones.Head, First(Part.Head, Side.None));
            map.Set(HumanBodyBones.Neck, First(Part.Neck, Side.None));
            // Spine: the lowest spine bone; chest: the named chest, else the highest spine bone.
            var spines = found.TryGetValue((Part.Spine, Side.None), out var sp) ? sp : new List<Transform>();
            spines.Sort((a, b) => depth[a].CompareTo(depth[b]));
            var chest = First(Part.Chest, Side.None);
            if (chest == null && spines.Count > 1) chest = spines[spines.Count > 2 ? 1 : spines.Count - 1];
            map.Set(HumanBodyBones.Spine, spines.Count > 0 && spines[0] != chest ? spines[0] : null);
            map.Set(HumanBodyBones.Chest, chest);
            foreach (var side in new[] { Side.Left, Side.Right })
            {
                bool l = side == Side.Left;
                var upperArm = First(Part.UpperArm, side);
                var lowerArm = First(Part.LowerArm, side, upperArm);
                var upperLeg = First(Part.UpperLeg, side);
                var lowerLeg = First(Part.LowerLeg, side, upperLeg);
                map.Set(l ? HumanBodyBones.LeftUpperArm : HumanBodyBones.RightUpperArm, upperArm);
                map.Set(l ? HumanBodyBones.LeftLowerArm : HumanBodyBones.RightLowerArm, lowerArm);
                map.Set(l ? HumanBodyBones.LeftHand : HumanBodyBones.RightHand, First(Part.Hand, side, lowerArm));
                map.Set(l ? HumanBodyBones.LeftUpperLeg : HumanBodyBones.RightUpperLeg, upperLeg);
                map.Set(l ? HumanBodyBones.LeftLowerLeg : HumanBodyBones.RightLowerLeg, lowerLeg);
                map.Set(l ? HumanBodyBones.LeftFoot : HumanBodyBones.RightFoot, First(Part.Foot, side, lowerLeg));
            }
            return map;
        }
    }
}
