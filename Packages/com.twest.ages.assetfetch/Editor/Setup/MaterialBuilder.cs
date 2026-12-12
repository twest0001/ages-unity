// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Builds URP Lit materials from texture sets and from imported materials.</summary>
    public static class MaterialBuilder
    {
        public const string LitShader = "Universal Render Pipeline/Lit";

        public static Shader Lit => Shader.Find(LitShader);

        /// <summary>A URP Lit material from a texture set. Generated maps (mask, flipped normal, colour with alpha) go to <paramref name="generatedFolder"/>.</summary>
        public static Material FromSet(TextureSet set, string name, string materialFolder, string generatedFolder, AssetSetupOptions o, bool twoSided, List<string> notes)
        {
            var mat = new Material(Lit) { name = name };
            string albedo = set.Get(MapKind.Albedo);
            if (albedo != null && set.Has(MapKind.Opacity))
            {
                var color = TexturePixels.Load(albedo);
                var opacity = TexturePixels.Load(set.Get(MapKind.Opacity));
                if (color != null && opacity != null)
                {
                    albedo = TexturePixels.Save(MaskPacker.WithAlpha(color, opacity), $"{generatedFolder}/{name}_albedo.png", MapKind.Albedo);
                    notes?.Add($"{name}: opacity merged into the color map, alpha clip on.");
                    Clip(mat);
                }
            }
            if (albedo != null)
            {
                TexturePixels.Configure(albedo, MapKind.Albedo);
                mat.SetTexture("_BaseMap", AssetDatabase.LoadAssetAtPath<Texture2D>(albedo));
                mat.SetColor("_BaseColor", Color.white);
            }

            string normal = set.Get(MapKind.Normal);
            if (normal == null && set.Has(MapKind.NormalDX))
            {
                var dx = TexturePixels.Load(set.Get(MapKind.NormalDX));
                if (dx != null)
                {
                    normal = TexturePixels.Save(MaskPacker.FlipGreen(dx), $"{generatedFolder}/{name}_normal.png", MapKind.Normal);
                    notes?.Add($"{name}: DirectX normal map converted to OpenGL.");
                }
            }
            if (normal != null)
            {
                TexturePixels.Configure(normal, MapKind.Normal);
                mat.SetTexture("_BumpMap", AssetDatabase.LoadAssetAtPath<Texture2D>(normal));
                mat.SetFloat("_BumpScale", 1f);
                mat.EnableKeyword("_NORMALMAP");
            }

            bool hasMaskInputs = set.Has(MapKind.Packed) || set.Has(MapKind.Roughness) || set.Has(MapKind.Gloss) || set.Has(MapKind.Metallic) || set.Has(MapKind.Occlusion);
            if (hasMaskInputs && o.packMaskMap)
            {
                Pixels Read(MapKind k) => set.Has(k) ? TexturePixels.Load(set.Get(k)) : null;
                var rough = Read(MapKind.Roughness) ?? Read(MapKind.Gloss);
                var mask = MaskPacker.Pack(Read(MapKind.Metallic), Read(MapKind.Occlusion), rough, Read(MapKind.Packed), !set.Has(MapKind.Roughness) && set.Has(MapKind.Gloss), 0.35f);
                string path = TexturePixels.Save(mask, $"{generatedFolder}/{name}_mask.png", MapKind.Metallic);
                var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
                UseMask(mat, tex);
                notes?.Add($"{name}: metal, occlusion and roughness packed into {Path.GetFileName(path)} (R metal, G occlusion, A smoothness).");
            }
            else
            {
                mat.SetFloat("_Metallic", 0f);
                mat.SetFloat("_Smoothness", 0.35f);
            }

            string emissive = set.Get(MapKind.Emissive);
            if (emissive != null)
            {
                TexturePixels.Configure(emissive, MapKind.Emissive);
                mat.SetTexture("_EmissionMap", AssetDatabase.LoadAssetAtPath<Texture2D>(emissive));
                mat.SetColor("_EmissionColor", Color.white);
                mat.EnableKeyword("_EMISSION");
                mat.globalIlluminationFlags = MaterialGlobalIlluminationFlags.BakedEmissive;
            }

            if (twoSided) TwoSided(mat);
            return Save(mat, materialFolder);
        }

        /// <summary>A URP Lit material from an imported one (colour, and the maps it names). Used when a model came with no texture files to group.</summary>
        public static Material Convert(Material src, string name, string materialFolder, string generatedFolder, AssetSetupOptions o, bool twoSided, List<string> notes)
        {
            var mat = new Material(Lit) { name = name };
            Color color = Color.white;
            foreach (string p in new[] { "_BaseColor", "_Color", "baseColorFactor" })
                if (src != null && src.HasProperty(p)) { color = src.GetColor(p); break; }
            mat.SetColor("_BaseColor", color);
            Texture Tex(params string[] names)
            {
                if (src == null) return null;
                foreach (string n in names) if (src.HasProperty(n) && src.GetTexture(n) != null) return src.GetTexture(n);
                return null;
            }
            var baseTex = Tex("_BaseMap", "_MainTex", "baseColorTexture");
            if (baseTex != null) mat.SetTexture("_BaseMap", baseTex);
            var normal = Tex("_BumpMap", "normalTexture");
            if (normal != null) { mat.SetTexture("_BumpMap", normal); mat.EnableKeyword("_NORMALMAP"); }
            var em = Tex("_EmissionMap", "emissiveTexture");
            if (em != null) { mat.SetTexture("_EmissionMap", em); mat.SetColor("_EmissionColor", Color.white); mat.EnableKeyword("_EMISSION"); }

            // glTF: G roughness, B metallic in one map; the occlusion map is separate.
            var mr = Tex("metallicRoughnessTexture");
            var occ = Tex("_OcclusionMap", "occlusionTexture");
            if (mr != null && o.packMaskMap)
            {
                var packed = MaskPacker.FromGltf(TexturePixels.FromTexture(mr), TexturePixels.FromTexture(occ));
                string path = TexturePixels.Save(packed, $"{generatedFolder}/{name}_mask.png", MapKind.Metallic);
                UseMask(mat, AssetDatabase.LoadAssetAtPath<Texture2D>(path));
                notes?.Add($"{name}: glTF metal-roughness map repacked for URP.");
            }
            else
            {
                float metallic = src != null && src.HasProperty("metallicFactor") ? src.GetFloat("metallicFactor") : src != null && src.HasProperty("_Metallic") ? src.GetFloat("_Metallic") : 0f;
                float smooth = src != null && src.HasProperty("roughnessFactor") ? 1f - src.GetFloat("roughnessFactor") : src != null && src.HasProperty("_Glossiness") ? src.GetFloat("_Glossiness") : 0.35f;
                mat.SetFloat("_Metallic", metallic);
                mat.SetFloat("_Smoothness", smooth);
            }
            foreach (string ep in new[] { "emissiveFactor", "_EmissionColor" })
                if (em != null && src.HasProperty(ep)) { var e = src.GetColor(ep); if (e.maxColorComponent > 0f) mat.SetColor("_EmissionColor", e); break; }
            if (src != null && (src.IsKeywordEnabled("_ALPHATEST_ON") || (src.HasProperty("_AlphaClip") && src.GetFloat("_AlphaClip") > 0.5f)))
            {
                Clip(mat);
                if (src.HasProperty("alphaCutoff") && src.GetFloat("alphaCutoff") > 0f) mat.SetFloat("_Cutoff", src.GetFloat("alphaCutoff"));
                else if (src.HasProperty("_Cutoff")) mat.SetFloat("_Cutoff", src.GetFloat("_Cutoff"));
            }
            // glTF "doubleSided": glTFast records it as double-sided GI; Unity's own materials use _Cull 0.
            if (twoSided || (src != null && (src.doubleSidedGI || (src.HasProperty("_Cull") && src.GetFloat("_Cull") == 0f)))) TwoSided(mat);
            return Save(mat, materialFolder);
        }

        static void UseMask(Material mat, Texture2D mask)
        {
            mat.SetTexture("_MetallicGlossMap", mask);
            mat.SetTexture("_OcclusionMap", mask);
            mat.SetFloat("_Metallic", 1f);
            mat.SetFloat("_Smoothness", 1f);
            mat.SetFloat("_OcclusionStrength", 1f);
            mat.SetFloat("_SmoothnessTextureChannel", 0f);
            mat.EnableKeyword("_METALLICSPECGLOSSMAP");
            mat.EnableKeyword("_OCCLUSIONMAP");
        }

        /// <summary>Alpha clip (cut-out) at 0.5 using the colour map's alpha.</summary>
        public static void Clip(Material mat)
        {
            mat.SetFloat("_AlphaClip", 1f);
            mat.SetFloat("_Cutoff", 0.5f);
            mat.EnableKeyword("_ALPHATEST_ON");
            mat.renderQueue = 2450;
        }

        /// <summary>Draw both faces (cull off) and light them from either side.</summary>
        public static void TwoSided(Material mat)
        {
            mat.SetFloat("_Cull", 0f);
            mat.doubleSidedGI = true;
        }

        static Material Save(Material mat, string folder)
        {
            Directory.CreateDirectory(Path.Combine(Path.GetDirectoryName(Application.dataPath), folder));
            string path = folder + "/" + mat.name + ".mat";
            var existing = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (existing != null)
            {
                EditorUtility.CopySerialized(mat, existing);
                Object.DestroyImmediate(mat);
                EditorUtility.SetDirty(existing);
                return existing;
            }
            AssetDatabase.CreateAsset(mat, path);
            return mat;
        }
    }
}
