// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>Gear that is built from simple shapes, sized to the character.</summary>
    public enum OutfitPart
    {
        [Tooltip("Use the prefab.")] None,
        [Tooltip("A high-visibility vest with reflective stripes, on the chest.")] Vest,
        [Tooltip("A hard hat on the head.")] HardHat,
        [Tooltip("A pair of work boots on the feet.")] Boots,
    }

    /// <summary>Replaces the materials of one or more material slots.</summary>
    [Serializable]
    public sealed class MaterialSwap
    {
        [Tooltip("Words to look for in the material name (or the renderer name), separated by commas, in any case. Example: shirt, top, jacket.")] public string match = "shirt, top, jacket";
        [Tooltip("Look in the renderer name as well as the material name.")] public bool matchRenderer = true;
        [Tooltip("The material that replaces the matching slots.")] public Material material;
    }

    /// <summary>A piece of gear on a bone: a prefab or a built-in shape.</summary>
    [Serializable]
    public sealed class OutfitAttachment
    {
        public string label = "Vest";
        [Tooltip("The bone the gear follows.")] public HumanBodyBones bone = HumanBodyBones.Chest;
        [Tooltip("A built-in piece of gear; None uses the prefab below.")] public OutfitPart part = OutfitPart.None;
        [Tooltip("The model to attach when Part is None.")] public GameObject prefab;
        [Tooltip("Main material of a built-in part.")] public Material material;
        [Tooltip("Second material of a built-in part (reflective stripes, brim).")] public Material accent;
        [Tooltip("Offset from the bone in the character's own space, in meters.")] public Vector3 offset;
        [Tooltip("Rotation in degrees, in the character's own space.")] public Vector3 euler;
        [Tooltip("Scale of a prefab.")] public Vector3 scale = Vector3.one;
    }

    /// <summary>A set of looks for a character: material swaps and gear on bones. Apply it with an Outfit Swapper.</summary>
    [CreateAssetMenu(menuName = "AGES/Character Setup/Outfit", fileName = "Outfit")]
    [Icon("Packages/com.twest.ages.charactersetup/Editor/Icons/AgesCharactersetupAsset.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.charactersetup/Documentation~/index.md")]
    public sealed class CharacterOutfit : ScriptableObject
    {
        public List<MaterialSwap> swaps = new List<MaterialSwap>();
        public List<OutfitAttachment> attachments = new List<OutfitAttachment>();
    }

    /// <summary>The materials of the built-in outfits. A factory may save them as assets (the editor does).</summary>
    public static class OutfitMaterials
    {
        /// <summary>Makes a material of the active render pipeline's lit shader.</summary>
        public static Material Create(string name, Color colour, Color emission = default, float smoothness = 0.2f)
        {
            var shader = Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard");
            var m = new Material(shader) { name = name };
            if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", colour);
            if (m.HasProperty("_Color")) m.SetColor("_Color", colour);
            if (m.HasProperty("_Smoothness")) m.SetFloat("_Smoothness", smoothness);
            if (m.HasProperty("_Glossiness")) m.SetFloat("_Glossiness", smoothness);
            if (emission.maxColorComponent > 0f && m.HasProperty("_EmissionColor"))
            {
                m.EnableKeyword("_EMISSION");
                m.SetColor("_EmissionColor", emission);
                m.globalIlluminationFlags = MaterialGlobalIlluminationFlags.BakedEmissive;
            }
            return m;
        }

        public static readonly Color HiVisYellow = new Color(0.78f, 1f, 0.05f);
        public static readonly Color HiVisOrange = new Color(1f, 0.38f, 0.02f);
        public static readonly Color Reflective = new Color(0.82f, 0.84f, 0.86f);
    }

    /// <summary>Ready-made outfits.</summary>
    public static class OutfitPresets
    {
        public delegate Material MaterialFactory(string name, Color colour, Color emission, float smoothness);

        static MaterialFactory Default => (n, c, e, s) => OutfitMaterials.Create(n, c, e, s);

        /// <summary>A hi-vis vest with reflective stripes and a hard hat; the shirt turns hi-vis too.</summary>
        public static void FillHiVis(CharacterOutfit outfit, MaterialFactory factory = null)
        {
            factory ??= Default;
            var hiVis = factory("Hi-vis Yellow", OutfitMaterials.HiVisYellow, OutfitMaterials.HiVisYellow * 0.25f, 0.25f);
            var stripe = factory("Reflective Stripe", OutfitMaterials.Reflective, Color.black, 0.85f);
            var hat = factory("Hard Hat White", new Color(0.93f, 0.93f, 0.9f), Color.black, 0.5f);
            outfit.swaps.Clear();
            outfit.attachments.Clear();
            outfit.attachments.Add(new OutfitAttachment { label = "Hi-vis vest", bone = HumanBodyBones.Chest, part = OutfitPart.Vest, material = hiVis, accent = stripe });
            outfit.attachments.Add(new OutfitAttachment { label = "Hard hat", bone = HumanBodyBones.Head, part = OutfitPart.HardHat, material = hat, accent = stripe });
        }

        /// <summary>The shirt, top and jacket materials swapped for one colour (no gear).</summary>
        public static void FillShirtSwap(CharacterOutfit outfit, Material material)
        {
            outfit.swaps.Clear();
            outfit.attachments.Clear();
            outfit.swaps.Add(new MaterialSwap { material = material });
        }
    }
}
