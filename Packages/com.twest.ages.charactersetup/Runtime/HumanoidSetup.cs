// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>One thing a character needs, with a look-first check and the change that does it.</summary>
    public sealed class SetupStep
    {
        public string Id;
        public string Name;
        /// <summary>What the step checks or does, in a sentence.</summary>
        public string Detail;
        public Func<bool> IsDone;
        /// <summary>Does the step. Null when it cannot be done automatically.</summary>
        public Action Apply;
        /// <summary>Why it cannot be done automatically (when <see cref="Apply"/> is null).</summary>
        public string Problem;
    }

    /// <summary>What the one-click setup puts on a character.</summary>
    [Serializable]
    public sealed class HumanoidSetupOptions
    {
        public RagdollBuildOptions ragdoll = new RagdollBuildOptions();
        [Tooltip("Add a capsule collider on the root when the character has no collider or character controller.")] public bool rootCollider = true;
        [Tooltip("Scale a character that is far from human size (a model exported in centimeters or meters by mistake) to Target Height.")] public bool normalizeSize = true;
        [Min(0.5f), Tooltip("Height a character outside 0.9 to 2.6 m is scaled to.")] public float targetHeight = 1.8f;
        [Tooltip("Add Ragdoll Wind.")] public bool wind = true;
        [Tooltip("Add an Outfit Swapper.")] public bool outfitSwapper = true;
        [Tooltip("Outfit given to the Outfit Swapper, if it has none.")] public CharacterOutfit outfit;
    }

    /// <summary>
    /// The one-click setup of a humanoid character: Animator, root collider, ragdoll bodies and joints with human
    /// limits, the character ragdoll component, wind and an outfit swapper. Every step looks first, so a second run
    /// changes nothing. The Character Setup window and the Hub use the same steps.
    /// </summary>
    public static class HumanoidSetup
    {
        public static List<SetupStep> Steps(GameObject root, HumanoidSetupOptions options = null)
        {
            options ??= new HumanoidSetupOptions();
            var steps = new List<SetupStep>();
            HumanoidBoneMap Map() => HumanoidBoneMap.Auto(root);

            steps.Add(new SetupStep
            {
                Id = "animator", Name = "Animator",
                Detail = "The character has an Animator, so animations play and the ragdoll can blend back to them.",
                IsDone = () => root.GetComponentInChildren<Animator>(true) != null,
                Apply = () => AddComponent<Animator>(root),
            });

            var missing = Map().Missing();
            steps.Add(new SetupStep
            {
                Id = "bones", Name = "Humanoid bones",
                Detail = "Hips, head, both arms and both legs are found (from the humanoid Avatar, or by name).",
                IsDone = () => Map().IsComplete,
                Problem = missing.Count == 0 ? null : "Missing bones: " + string.Join(", ", missing) +
                          ". Set the model up as Humanoid in its import settings and check the bone mapping.",
            });

            if (options.normalizeSize && missing.Count == 0)
            {
                float Height() => HumanoidRagdollBuilder.EstimateHeight(Map(), root.transform);
                bool Sane() { float h = Height(); return h <= 0f || (h >= 0.9f && h <= 2.6f) || HumanoidRagdollBuilder.HasRagdoll(Map()); }
                steps.Add(new SetupStep
                {
                    Id = "size", Name = "Human size",
                    Detail = $"A character between 0.9 and 2.6 m tall: mass, joints and pushes are tuned for people, so a model that came in at the wrong scale is scaled to {options.targetHeight:0.0#} m.",
                    IsDone = Sane,
                    Apply = () => { float h = Height(); if (h > 0.01f) root.transform.localScale *= options.targetHeight / h; },
                });
            }

            if (options.rootCollider)
                steps.Add(new SetupStep
                {
                    Id = "collider", Name = "Root collider",
                    Detail = "A capsule on the character's root, so it can be bumped, triggered and found by physics queries.",
                    IsDone = () => HasRootCollider(root),
                    Apply = () => AddRootCollider(root, Map(), options.ragdoll),
                });

            steps.Add(new SetupStep
            {
                Id = "ragdoll", Name = "Ragdoll bodies and joints",
                Detail = "A collider and Rigidbody on each major bone, joined with human joint limits.",
                IsDone = () => { var m = Map(); return m.IsComplete && HumanoidRagdollBuilder.HasRagdoll(m); },
                Apply = () => BuildRagdoll(root, Map(), options),
            });

            steps.Add(new SetupStep
            {
                Id = "component", Name = "Character ragdoll",
                Detail = "The Character Ragdoll component: fall, stumble, get up and push.",
                IsDone = () =>
                {
                    var r = root.GetComponent<AgesCharacterRagdoll>();
                    return r != null && r.bodies.Count >= 10 && r.bodies[0].body != null;
                },
                Apply = () => Link(root, Map(), options),
            });

            if (options.wind)
                steps.Add(new SetupStep
                {
                    Id = "wind", Name = "Ragdoll wind",
                    Detail = "Wind pushes the character: drag on a ragdoll, stumbles and knockdowns for a standing one.",
                    IsDone = () => root.GetComponent<RagdollWind>() != null,
                    Apply = () => AddComponent<RagdollWind>(root).ragdoll = root.GetComponent<AgesCharacterRagdoll>(),
                });

            if (options.outfitSwapper)
                steps.Add(new SetupStep
                {
                    Id = "outfit", Name = "Outfit swapper",
                    Detail = "Swap materials and add gear such as a hi-vis vest.",
                    IsDone = () => root.GetComponent<OutfitSwapper>() != null,
                    Apply = () =>
                    {
                        var s = AddComponent<OutfitSwapper>(root);
                        if (options.outfit != null) s.outfit = options.outfit;
                    },
                });
            return steps;
        }

        /// <summary>Runs every open step; returns what was done and what could not be.</summary>
        public static (List<string> done, List<string> problems) Run(GameObject root, HumanoidSetupOptions options = null)
        {
            var done = new List<string>();
            var problems = new List<string>();
            foreach (var step in Steps(root, options))
            {
                if (step.IsDone()) continue;
                if (step.Apply == null) { problems.Add($"{step.Name}: {step.Problem}"); continue; }
                try { step.Apply(); done.Add(step.Name); }
                catch (Exception e) { problems.Add($"{step.Name}: {e.Message}"); }
            }
            return (done, problems);
        }

        /// <summary>True when every step is done.</summary>
        public static bool IsReady(GameObject root, HumanoidSetupOptions options = null)
        {
            foreach (var step in Steps(root, options)) if (!step.IsDone()) return false;
            return true;
        }

        /// <summary>Adds a component; the editor swaps this for an Undo-recorded add.</summary>
        public static Func<GameObject, Type, Component> ComponentAdder = (go, type) => go.AddComponent(type);

        static T AddComponent<T>(GameObject go) where T : Component => (T)ComponentAdder(go, typeof(T));

        static bool HasRootCollider(GameObject root)
        {
            if (root.GetComponent<CharacterController>() != null) return true;
            foreach (var c in root.GetComponents<Collider>()) if (!c.isTrigger) return true;
            return false;
        }

        static void AddRootCollider(GameObject root, HumanoidBoneMap map, RagdollBuildOptions o)
        {
            float h = o.height > 0 ? o.height : HumanoidRagdollBuilder.EstimateHeight(map, root.transform);
            var c = (CapsuleCollider)ComponentAdder(root, typeof(CapsuleCollider));
            var s = root.transform.lossyScale;
            float sy = Mathf.Max(1e-4f, Mathf.Abs(s.y));
            c.direction = 1;
            c.height = h / sy;
            c.radius = Mathf.Min(0.3f * h, 0.45f) / Mathf.Max(1e-4f, Mathf.Max(Mathf.Abs(s.x), Mathf.Abs(s.z)));
            c.center = new Vector3(0f, h * 0.5f / sy, 0f);
        }

        static void BuildRagdoll(GameObject root, HumanoidBoneMap map, HumanoidSetupOptions options)
        {
            var bodies = HumanoidRagdollBuilder.Build(map, root.transform, options.ragdoll);
            if (bodies.Count == 0) throw new InvalidOperationException("no bones to build from");
        }

        /// <summary>Fills the Character Ragdoll component from the bodies on the bones.</summary>
        static void Link(GameObject root, HumanoidBoneMap map, HumanoidSetupOptions options)
        {
            var ragdoll = root.GetComponent<AgesCharacterRagdoll>();
            if (ragdoll == null) ragdoll = AddComponent<AgesCharacterRagdoll>(root);
            ragdoll.animator = root.GetComponentInChildren<Animator>(true);
            ragdoll.bodies = CollectBodies(map);
            ragdoll.disableColliders.Clear();
            ragdoll.disableBehaviours.Clear();
            foreach (var c in root.GetComponents<Collider>()) if (!c.isTrigger) ragdoll.disableColliders.Add(c);
        }

        /// <summary>The bodies and joints on the mapped bones, in recipe order (parents first).</summary>
        public static List<RagdollBodyRef> CollectBodies(HumanoidBoneMap map)
        {
            var list = new List<RagdollBodyRef>();
            foreach (var part in RagdollRecipe.Parts)
            {
                var bone = map.Get(part.bone);
                if (bone == null) continue;
                var rb = bone.GetComponent<Rigidbody>();
                if (rb == null) continue;
                list.Add(new RagdollBodyRef
                {
                    role = part.bone, bone = bone, body = rb, joint = bone.GetComponent<ConfigurableJoint>(),
                    collider = bone.GetComponent<Collider>(), restLocalRotation = bone.localRotation, restLocalPosition = bone.localPosition,
                });
            }
            return list;
        }
    }
}
