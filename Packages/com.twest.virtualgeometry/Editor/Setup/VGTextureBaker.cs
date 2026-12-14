// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace VirtualGeometry.EditorTools
{
    /// <summary>The slices a material's textures got in the texture set (-1 = none).</summary>
    public struct VGSlices
    {
        public int baseMap, normalMap, maskMap;
        public static VGSlices None => new VGSlices { baseMap = -1, normalMap = -1, maskMap = -1 };
    }

    /// <summary>
    /// Packs the URP Lit textures of converted objects into the texture set: sRGB base maps, tangent-space normal maps,
    /// and mask maps (R metallic, G occlusion, A smoothness, the way URP reads its metallic and occlusion maps).
    /// Slices are only ever appended, so the slices stored on renderers stay valid.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGTextureBaker
    {
        public const string SetName = "VG Texture Set";
        static VGTextureSet s_Set;
        static List<string> s_Base, s_Normal, s_Mask;
        static bool s_Dirty;

        public static string SetPath => $"{VGProjectSettings.DataFolder}/{SetName}.asset";

        /// <summary>The texture set of the project, created when missing.</summary>
        public static VGTextureSet GetOrCreateSet()
        {
            if (s_Set == null)
            {
                s_Set = AssetDatabase.LoadAssetAtPath<VGTextureSet>(SetPath);
                if (s_Set == null)
                {
                    AgesPaths.Ensure(VGProjectSettings.DataFolder);
                    s_Set = ScriptableObject.CreateInstance<VGTextureSet>();
                    AssetDatabase.CreateAsset(s_Set, SetPath);
                }
                s_Base = s_Set.baseKeys.ToList();
                s_Normal = s_Set.normalKeys.ToList();
                s_Mask = s_Set.maskKeys.ToList();
            }
            return s_Set;
        }

        static int Slot(List<string> keys, string key)
        {
            int i = keys.IndexOf(key);
            if (i >= 0) return i;
            keys.Add(key);
            s_Dirty = true;
            return keys.Count - 1;
        }

        static string Guid(Texture t)
        {
            if (t == null || !AssetDatabase.Contains(t)) return null;
            string p = AssetDatabase.GetAssetPath(t);
            return string.IsNullOrEmpty(p) ? null : AssetDatabase.AssetPathToGUID(p);
        }

        static Texture Tex(Material m, string prop, string keyword = null)
        {
            if (!m.HasProperty(prop)) return null;
            if (keyword != null && !m.IsKeywordEnabled(keyword)) return null;
            return m.GetTexture(prop) as Texture2D;
        }

        /// <summary>Assigns slices for the textures of one URP Lit material. Rebuild with <see cref="Flush"/> after a batch.</summary>
        public static VGSlices Resolve(Material m)
        {
            var r = VGSlices.None;
            if (m == null) return r;
            GetOrCreateSet();
            var baseTex = Tex(m, "_BaseMap") ?? Tex(m, "_MainTex");
            string g = Guid(baseTex);
            if (g != null) r.baseMap = Slot(s_Base, g);
            g = Guid(Tex(m, "_BumpMap", "_NORMALMAP"));
            if (g != null) r.normalMap = Slot(s_Normal, g);
            string metal = Guid(Tex(m, "_MetallicGlossMap", "_METALLICSPECGLOSSMAP"));
            string occ = Guid(Tex(m, "_OcclusionMap", "_OCCLUSIONMAP"));
            if (metal != null || occ != null) r.maskMap = Slot(s_Mask, (metal ?? "") + "|" + (occ ?? ""));
            return r;
        }

        /// <summary>Rebuilds the arrays when slices were added since the last build or the arrays are missing.</summary>
        public static void Flush()
        {
            if (s_Set == null) return;
            bool missing = (s_Base.Count > 0 && s_Set.baseMaps == null) || (s_Normal.Count > 0 && s_Set.normalMaps == null)
                           || (s_Mask.Count > 0 && s_Set.maskMaps == null);
            if (!s_Dirty && !missing) return;
            Bake(s_Set, s_Base, s_Normal, s_Mask);
            s_Dirty = false;
        }

        /// <summary>Forgets cached state (tests, domain-independent resets).</summary>
        public static void Reset() { s_Set = null; s_Base = s_Normal = s_Mask = null; s_Dirty = false; }

        // ---------------------------------------------------------------- baking

        static void Bake(VGTextureSet set, List<string> bases, List<string> normals, List<string> masks)
        {
            int size = Mathf.Clamp(Mathf.NextPowerOfTwo(set.size), 64, 4096);
            var rt = RenderTexture.GetTemporary(size, size, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
            var rtSrgb = RenderTexture.GetTemporary(size, size, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            try
            {
                set.baseMaps = Store(set, "Base Maps", bases.Count == 0 ? null : MakeArray(size, bases.Count, false, i => Read(Load(bases[i]), rtSrgb, size, false)), set.baseMaps);
                set.normalMaps = Store(set, "Normal Maps", normals.Count == 0 ? null : MakeArray(size, normals.Count, true, i => ReadNormal(Load(normals[i]), rt, size)), set.normalMaps);
                set.maskMaps = Store(set, "Mask Maps", masks.Count == 0 ? null : MakeArray(size, masks.Count, true, i => ReadMask(masks[i], rt, size)), set.maskMaps);
            }
            finally { RenderTexture.ReleaseTemporary(rt); RenderTexture.ReleaseTemporary(rtSrgb); }
            set.baseKeys = bases.ToArray();
            set.normalKeys = normals.ToArray();
            set.maskKeys = masks.ToArray();
            EditorUtility.SetDirty(set);
            AssetDatabase.SaveAssetIfDirty(set);
            AssetDatabase.Refresh();
        }

        static Texture2D Load(string guid) => AssetDatabase.LoadAssetAtPath<Texture2D>(AssetDatabase.GUIDToAssetPath(guid));

        static Color32[] Read(Texture src, RenderTexture rt, int size, bool linear)
        {
            if (src == null) return Fill(size, linear ? new Color32(0, 0, 0, 255) : new Color32(255, 255, 255, 255));
            Graphics.Blit(src, rt);
            return ReadRt(rt, size, linear);
        }

        static Color32[] ReadRt(RenderTexture rt, int size, bool linear)
        {
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(size, size, TextureFormat.RGBA32, false, linear);
            tex.ReadPixels(new Rect(0, 0, size, size), 0, 0);
            RenderTexture.active = prev;
            var px = tex.GetPixels32();
            UnityEngine.Object.DestroyImmediate(tex);
            return px;
        }

        static Color32[] Fill(int size, Color32 c)
        {
            var px = new Color32[size * size];
            for (int i = 0; i < px.Length; i++) px[i] = c;
            return px;
        }

        // Normal maps are sampled with their stored channels: DXT5nm keeps x in alpha, other formats x in red.
        static Color32[] ReadNormal(Texture2D src, RenderTexture rt, int size)
        {
            if (src == null) return Fill(size, new Color32(128, 128, 255, 255));
            var px = Read(src, rt, size, true);
            bool ag = src.format == TextureFormat.DXT5 || src.format == TextureFormat.DXT5Crunched;
            for (int i = 0; i < px.Length; i++)
            {
                float x = (ag ? px[i].a : px[i].r) / 255f * 2f - 1f, y = px[i].g / 255f * 2f - 1f;
                float z = Mathf.Sqrt(Mathf.Clamp01(1f - x * x - y * y));
                px[i] = new Color32((byte)Mathf.RoundToInt((x * 0.5f + 0.5f) * 255f), (byte)Mathf.RoundToInt((y * 0.5f + 0.5f) * 255f),
                                    (byte)Mathf.RoundToInt((z * 0.5f + 0.5f) * 255f), 255);
            }
            return px;
        }

        // URP: metallic from the metallic map's R, smoothness from its A (times _Smoothness), occlusion from the occlusion map's G.
        static Color32[] ReadMask(string key, RenderTexture rt, int size)
        {
            var parts = key.Split('|');
            var metal = parts[0].Length > 0 ? Read(Load(parts[0]), rt, size, true) : null;
            var occ = parts.Length > 1 && parts[1].Length > 0 ? Read(Load(parts[1]), rt, size, true) : null;
            var px = new Color32[size * size];
            for (int i = 0; i < px.Length; i++)
                px[i] = new Color32(metal != null ? metal[i].r : (byte)0, occ != null ? occ[i].g : (byte)255, 0, metal != null ? metal[i].a : (byte)255);
            return px;
        }

        static Texture2DArray MakeArray(int size, int count, bool linear, Func<int, Color32[]> pixels)
        {
            var array = new Texture2DArray(size, size, count, TextureFormat.BC7, true, linear) { wrapMode = TextureWrapMode.Repeat, filterMode = FilterMode.Trilinear, anisoLevel = 8 };
            for (int i = 0; i < count; i++)
            {
                var tex = new Texture2D(size, size, TextureFormat.RGBA32, true, linear);
                tex.SetPixels32(pixels(i));
                tex.Apply(true);
                EditorUtility.CompressTexture(tex, TextureFormat.BC7, TextureCompressionQuality.Fast);
                for (int mip = 0; mip < array.mipmapCount; mip++) Graphics.CopyTexture(tex, 0, mip, array, i, mip);
                UnityEngine.Object.DestroyImmediate(tex);
            }
            return array;
        }

        // The array is a sub-asset of a binary holder (see VGTextureArrayFile), so it stays binary in projects that force
        // text serialization. The file and its GUID are kept across rebakes; only the array inside is replaced.
        static Texture2DArray Store(VGTextureSet set, string name, Texture2DArray array, Texture2DArray old)
        {
            string path = $"{VGProjectSettings.DataFolder}/{SetName} {name}.asset";
            var file = AssetDatabase.LoadMainAssetAtPath(path) as VGTextureArrayFile;
            if (file == null && File.Exists(path)) AssetDatabase.DeleteAsset(path);
            if (array == null)
            {
                if (file != null) AssetDatabase.DeleteAsset(path);
                return null;
            }
            array.name = $"{SetName} {name}";
            if (file == null)
            {
                file = ScriptableObject.CreateInstance<VGTextureArrayFile>();
                file.name = array.name;
                AssetDatabase.CreateAsset(file, path);
            }
            else
            {
                foreach (var sub in AssetDatabase.LoadAllAssetRepresentationsAtPath(path))
                    if (sub != null) { AssetDatabase.RemoveObjectFromAsset(sub); UnityEngine.Object.DestroyImmediate(sub, true); }
            }
            AssetDatabase.AddObjectToAsset(array, file);
            EditorUtility.SetDirty(file);
            AssetDatabase.SaveAssetIfDirty(file);
            return array;
        }
    }
}
