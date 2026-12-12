// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.CharacterSetup
{
    /// <summary>Puts a <see cref="CharacterOutfit"/> on a character and takes it off again.</summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Character Setup/Outfit Swapper")]
    [Icon("Packages/com.twest.ages.charactersetup/Editor/Icons/AgesCharactersetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.charactersetup/Documentation~/index.md")]
    public sealed class OutfitSwapper : MonoBehaviour
    {
        [Serializable]
        sealed class Backup
        {
            public Renderer renderer;
            public Material[] materials;
        }

        [Tooltip("The outfit to wear.")] public CharacterOutfit outfit;
        [Tooltip("Put the outfit on when the scene starts.")] public bool applyOnStart = true;
        [SerializeField, HideInInspector] List<Backup> backups = new List<Backup>();
        [SerializeField, HideInInspector] List<GameObject> spawned = new List<GameObject>();
        [SerializeField, HideInInspector] bool applied;

        public bool IsApplied => applied;
        /// <summary>The gear objects this swapper made.</summary>
        public IReadOnlyList<GameObject> Spawned => spawned;

        void Start()
        {
            if (applyOnStart && outfit != null && !applied) Apply();
        }

        /// <summary>Wears <see cref="outfit"/> (taking off the one worn before).</summary>
        public void Apply() => Apply(outfit);

        public void Apply(CharacterOutfit next)
        {
            Revert();
            outfit = next;
            if (next == null) return;
            var map = HumanoidBoneMap.Auto(gameObject);
            float height = HumanoidRagdollBuilder.EstimateHeight(map, transform);

            foreach (var renderer in GetComponentsInChildren<Renderer>(true))
            {
                if (renderer is ParticleSystemRenderer || renderer is TrailRenderer || renderer is LineRenderer) continue;
                var mats = renderer.sharedMaterials;
                Material[] original = null;
                for (int i = 0; i < mats.Length; i++)
                {
                    if (mats[i] == null) continue;
                    foreach (var swap in next.swaps)
                    {
                        if (swap == null || swap.material == null || !Matches(swap, mats[i], renderer)) continue;
                        original ??= (Material[])mats.Clone();
                        mats[i] = swap.material;
                        break;
                    }
                }
                if (original != null)
                {
                    backups.Add(new Backup { renderer = renderer, materials = original });
                    renderer.sharedMaterials = mats;
                }
            }

            foreach (var a in next.attachments)
            {
                if (a == null) continue;
                var bone = map.Get(a.bone);
                if (bone == null && a.bone != HumanBodyBones.Chest) continue;
                if (bone == null) bone = map.Get(HumanBodyBones.Spine) ?? map.Get(HumanBodyBones.Hips);
                if (bone == null) continue;
                var go = Build(a, bone, map, height);
                if (go != null) spawned.Add(go);
            }
            applied = true;
        }

        /// <summary>Takes the outfit off: the original materials come back and the gear is removed.</summary>
        public void Revert()
        {
            foreach (var b in backups)
                if (b != null && b.renderer != null) b.renderer.sharedMaterials = b.materials;
            backups.Clear();
            foreach (var go in spawned)
                if (go != null) DestroyNow(go);
            spawned.Clear();
            applied = false;
        }

        static void DestroyNow(UnityEngine.Object o)
        {
            if (Application.isPlaying) Destroy(o); else DestroyImmediate(o);
        }

        static bool Matches(MaterialSwap swap, Material material, Renderer renderer)
        {
            if (string.IsNullOrWhiteSpace(swap.match)) return false;
            string mName = material.name.ToLowerInvariant();
            string rName = swap.matchRenderer ? renderer.name.ToLowerInvariant() : null;
            foreach (var word in swap.match.Split(','))
            {
                string w = word.Trim().ToLowerInvariant();
                if (w.Length == 0) continue;
                if (mName.Contains(w) || rName != null && rName.Contains(w)) return true;
            }
            return false;
        }

        // ---- gear ------------------------------------------------------------------------------------------------

        GameObject Build(OutfitAttachment a, Transform bone, HumanoidBoneMap map, float h)
        {
            var root = new GameObject(string.IsNullOrEmpty(a.label) ? a.part.ToString() : a.label);
            root.transform.SetParent(bone, false);
            root.transform.rotation = transform.rotation;
            switch (a.part)
            {
                case OutfitPart.None:
                    if (a.prefab == null) { DestroyNow(root); return null; }
                    var instance = Instantiate(a.prefab, root.transform);
                    instance.transform.localScale = a.scale;
                    instance.transform.localPosition = Vector3.zero;
                    instance.transform.localRotation = Quaternion.identity;
                    break;
                case OutfitPart.Vest: BuildVest(root.transform, bone, h, a); break;
                case OutfitPart.HardHat: BuildHat(root.transform, bone, h, a); break;
                case OutfitPart.Boots: BuildBoots(root.transform, map, h, a); return root;
            }
            root.transform.position = root.transform.position + transform.TransformVector(a.offset);
            root.transform.rotation = transform.rotation * Quaternion.Euler(a.euler);
            return root;
        }

        /// <summary>A box in world dimensions under a parent whose scale may not be one.</summary>
        GameObject Box(Transform parent, string name, Vector3 worldCentre, Vector3 worldSize, Material material)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            var col = go.GetComponent<Collider>();
            if (col != null) DestroyNow(col);
            go.transform.SetParent(parent, false);
            go.transform.rotation = transform.rotation;
            go.transform.position = worldCentre;
            var s = parent.lossyScale;
            go.transform.localScale = new Vector3(worldSize.x / Mathf.Max(1e-4f, Mathf.Abs(s.x)), worldSize.y / Mathf.Max(1e-4f, Mathf.Abs(s.y)), worldSize.z / Mathf.Max(1e-4f, Mathf.Abs(s.z)));
            var r = go.GetComponent<Renderer>();
            if (material != null) r.sharedMaterial = material;
            return go;
        }

        void BuildVest(Transform parent, Transform bone, float h, OutfitAttachment a)
        {
            // The chest bone sits mid-ribs: the vest runs from about 0.64h to 0.80h of the character's height.
            Vector3 up = transform.up, right = transform.right, fwd = transform.forward;
            Vector3 c = bone.position + up * (0.015f * h);
            float tall = 0.2f * h, wide = 0.2f * h, deep = 0.125f * h, t = 0.012f * h;
            // Fit the vest to the real torso: the skinned mesh at chest height, without the arms.
            if (FitTorso(c, tall, h, out Vector3 fitCentre, out float fitWide, out float fitDeep))
            {
                c = fitCentre; wide = fitWide; deep = fitDeep;
            }
            Box(parent, "Front", c + fwd * (deep * 0.5f), new Vector3(wide, tall, t), a.material);
            Box(parent, "Back", c - fwd * (deep * 0.5f), new Vector3(wide, tall, t), a.material);
            Box(parent, "Side L", c - right * (wide * 0.5f), new Vector3(t, tall, deep), a.material);
            Box(parent, "Side R", c + right * (wide * 0.5f), new Vector3(t, tall, deep), a.material);
            Box(parent, "Strap L", c + up * (tall * 0.5f) - right * (wide * 0.3f), new Vector3(wide * 0.16f, t * 2f, deep), a.material);
            Box(parent, "Strap R", c + up * (tall * 0.5f) + right * (wide * 0.3f), new Vector3(wide * 0.16f, t * 2f, deep), a.material);
            foreach (float y in new[] { -0.2f, 0.18f })
            {
                Vector3 s = c + up * (tall * y);
                Box(parent, "Stripe front", s + fwd * (deep * 0.5f + t * 0.6f), new Vector3(wide * 1.02f, tall * 0.1f, t * 0.4f), a.accent);
                Box(parent, "Stripe back", s - fwd * (deep * 0.5f + t * 0.6f), new Vector3(wide * 1.02f, tall * 0.1f, t * 0.4f), a.accent);
            }
        }

        bool FitTorso(Vector3 c, float tall, float h, out Vector3 centre, out float wide, out float deep)
        {
            centre = c; wide = deep = 0f;
            Vector3 up = transform.up, right = transform.right, fwd = transform.forward;
            float minR = float.MaxValue, maxR = float.MinValue, minF = float.MaxValue, maxF = float.MinValue;
            int n = 0;
            var baked = new Mesh();
            var verts = new List<Vector3>();
            foreach (var smr in GetComponentsInChildren<SkinnedMeshRenderer>(false))
            {
                if (smr.sharedMesh == null) continue;
                smr.BakeMesh(baked, true);
                baked.GetVertices(verts);
                var toWorld = Matrix4x4.TRS(smr.transform.position, smr.transform.rotation, Vector3.one);
                foreach (var v in verts)
                {
                    Vector3 d = toWorld.MultiplyPoint3x4(v) - c;
                    if (Mathf.Abs(Vector3.Dot(d, up)) > tall * 0.5f) continue;
                    float r = Vector3.Dot(d, right);
                    if (Mathf.Abs(r) > 0.15f * h) continue; // the arms are further out than this
                    float f = Vector3.Dot(d, fwd);
                    minR = Mathf.Min(minR, r); maxR = Mathf.Max(maxR, r); minF = Mathf.Min(minF, f); maxF = Mathf.Max(maxF, f);
                    n++;
                }
            }
            DestroyNow(baked);
            if (n < 30) return false;
            wide = Mathf.Clamp(maxR - minR + 0.03f * h, 0.1f * h, 0.3f * h);
            deep = Mathf.Clamp(maxF - minF + 0.03f * h, 0.07f * h, 0.2f * h);
            centre = c + right * ((minR + maxR) * 0.5f) + fwd * ((minF + maxF) * 0.5f);
            return true;
        }

        void BuildHat(Transform parent, Transform bone, float h, OutfitAttachment a)
        {
            Vector3 up = transform.up, fwd = transform.forward;
            float r = 0.065f * h;
            Vector3 top = bone.position + up * (r * 1.45f);
            var dome = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            dome.name = "Dome";
            var col = dome.GetComponent<Collider>();
            if (col != null) DestroyNow(col);
            dome.transform.SetParent(parent, false);
            dome.transform.rotation = transform.rotation;
            dome.transform.position = top;
            var s = parent.lossyScale;
            Vector3 size = new Vector3(r * 2.15f, r * 1.5f, r * 2.3f);
            dome.transform.localScale = new Vector3(size.x / Mathf.Max(1e-4f, Mathf.Abs(s.x)), size.y / Mathf.Max(1e-4f, Mathf.Abs(s.y)), size.z / Mathf.Max(1e-4f, Mathf.Abs(s.z)));
            if (a.material != null) dome.GetComponent<Renderer>().sharedMaterial = a.material;
            Box(parent, "Brim", top - up * (r * 0.35f) + fwd * (r * 0.55f), new Vector3(r * 2.1f, r * 0.12f, r * 1.4f), a.material);
            Box(parent, "Stripe", top + up * (r * 0.1f), new Vector3(r * 0.35f, r * 1.25f, r * 2.35f), a.accent);
        }

        void BuildBoots(Transform parent, HumanoidBoneMap map, float h, OutfitAttachment a)
        {
            foreach (var foot in new[] { HumanBodyBones.LeftFoot, HumanBodyBones.RightFoot })
            {
                var bone = map.Get(foot);
                if (bone == null) continue;
                Vector3 c = bone.position + transform.forward * (0.05f * h) - transform.up * (0.01f * h);
                Box(bone, "Boot", c, new Vector3(0.085f * h, 0.07f * h, 0.17f * h), a.material);
            }
        }
    }
}
