// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace Ages.Materials.Editor
{
    /// <summary>Turns a layered material's topology into a URP shader asset.</summary>
    public static unsafe class AgesMaterialCompiler
    {
        public const string OutputFolder = "Assets/AgesGenerated/Materials";
        const string Root = "Packages/com.twest.ages.materials/";
        const string LibraryInclude = "\"ages_mat_surface.hlsl\"";

        /// <summary>Compiles one material. Returns null, or what went wrong.</summary>
        public static string Compile(AgesLayeredMaterial material)
        {
            AssetIds.Ensure(material);
            if (!material.RegisterAll()) return "A layer, blend or material was rejected; see the Console.";
            if (!MaterialsSystem.TryGet(out var api, out var ctx)) return "The materials library is not available.";

            var info = new AgesMatCompiled
            {
                size = (uint)sizeof(AgesMatCompiled),
                version = AgesMaterialsH.AGES_MAT_COMPILED_VERSION,
            };
            int r = api.material_compile(ctx, material.Id, null, &info);
            if (r < 0) return "Compile failed: " + Describe(r);

            ulong size;
            r = api.topology_hlsl(ctx, info.topology_hash, null, 0, &size);
            if (r == AgesAbiH.AGES_ERR_UNSUPPORTED) return "This library version has no HLSL generator: update the AGES Materials library.";
            if (r < 0) return "HLSL generation failed: " + Describe(r);
            var bytes = new byte[size];
            fixed (byte* p = bytes)
                r = api.topology_hlsl(ctx, info.topology_hash, p, size, &size);
            if (r < 0) return "HLSL generation failed: " + Describe(r);
            string generated = Encoding.UTF8.GetString(bytes, 0, (int)size - 1)
                .Replace(LibraryInclude, $"\"{Root}ShaderLibrary/ages_mat_surface.hlsl\"");

            string name = $"AgesMat_{info.topology_hash:x16}";
            string path = $"{OutputFolder}/{name}.shader";
            string text = Fill(name, info, generated);
            Directory.CreateDirectory(OutputFolder);
            if (!File.Exists(path) || File.ReadAllText(path) != text)
            {
                File.WriteAllText(path, text);
                AssetDatabase.ImportAsset(path);
            }
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            if (shader == null) return "Unity did not import " + path;
            Store(material, info.topology_hash, shader);
            return ShaderUtil.ShaderHasError(shader) ? "The generated shader has errors: " + path : null;
        }

        static string Describe(int r)
        {
            if (r == AgesMaterialsH.AGES_MAT_ERR_MISSING_ASSET) return "a layer, blend or material is missing.";
            if (r == AgesMaterialsH.AGES_MAT_ERR_CYCLE) return "a material contains itself.";
            if (r == AgesMaterialsH.AGES_MAT_ERR_TOO_DEEP) return "materials are nested too deeply.";
            if (r == AgesMaterialsH.AGES_MAT_ERR_TOO_MANY_SLABS) return "too many layers.";
            if (r == AgesMaterialsH.AGES_MAT_ERR_TOO_MANY_TEXTURES) return "more than 16 textures.";
            if (r == AgesMaterialsH.AGES_MAT_ERR_EMPTY) return "no layer is enabled.";
            return AgesCore.ResultName(r);
        }

        static string Fill(string name, in AgesMatCompiled info, string generated)
        {
            bool masked = info.blend_mode == AgesMaterialsH.AGES_MAT_BLEND_MASKED;
            bool translucent = info.blend_mode == AgesMaterialsH.AGES_MAT_BLEND_TRANSLUCENT;
            var properties = new StringBuilder();
            var textures = new StringBuilder();
            for (int i = 0; i < info.texture_count; ++i)
            {
                properties.Append($"        [HideInInspector] _AgesMatTex{i} (\"Texture {i}\", 2D) = \"white\" {{}}\n");
                textures.Append($"            TEXTURE2D(_AgesMatTex{i});\n");
            }
            var body = new StringBuilder();
            if (masked) body.Append("            #define AGES_MAT_MASKED\n");
            if (translucent) body.Append("            #define AGES_MAT_TRANSLUCENT\n");
            body.Append($"            #include \"{Root}Shaders/AgesMatUrp.hlsl\"\n");
            body.Append(textures);
            body.Append(generated).Append('\n');
            body.Append($"            #include \"{Root}Shaders/AgesMatUrpPasses.hlsl\"");

            return File.ReadAllText(Path.GetFullPath(Root + "Shaders/AgesLayered.shader.template"))
                .Replace("__NAME__", "Hidden/AGES/Materials/" + name)
                .Replace("__PROPERTIES__", properties.ToString())
                .Replace("__RENDERTYPE__", translucent ? "Transparent" : masked ? "TransparentCutout" : "Opaque")
                .Replace("__QUEUE__", translucent ? "Transparent" : masked ? "AlphaTest" : "Geometry")
                .Replace("__CULL__", (info.flags & AgesMaterialsH.AGES_MAT_MATERIAL_TWO_SIDED) != 0 ? "Off" : "Back")
                .Replace("__BLEND__", translucent ? "One OneMinusSrcAlpha" : "One Zero")
                .Replace("__ZWRITE__", translucent ? "Off" : "On")
                .Replace("__BODY__", body.ToString());
        }

        static void Store(AgesLayeredMaterial material, ulong hash, Shader shader)
        {
            List<MaterialVariant> variants = material.Variants;
            int at = variants.FindIndex(v => v.topologyHash == hash);
            if (at >= 0 && variants[at].shader == shader) return;
            var variant = new MaterialVariant { topologyHash = hash, shader = shader };
            if (at < 0) variants.Add(variant);
            else variants[at] = variant;
            EditorUtility.SetDirty(material);
        }
    }
}
