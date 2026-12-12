// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Reads the unit a model file says it was authored in: the unit of an FBX, or a unit named in glTF extras.</summary>
    public static class UnitHints
    {
        const int MaxJsonBytes = 32 * 1024 * 1024;

        public static string UnitName(float metersPerUnit)
        {
            if (Mathf.Approximately(metersPerUnit, 1f)) return "meters";
            if (Mathf.Abs(metersPerUnit - 0.01f) < 1e-5f) return "centimeters";
            if (Mathf.Abs(metersPerUnit - 0.001f) < 1e-6f) return "millimeters";
            if (Mathf.Abs(metersPerUnit - 0.0254f) < 1e-5f) return "inches";
            if (Mathf.Abs(metersPerUnit - 0.3048f) < 1e-4f) return "feet";
            return metersPerUnit.ToString("0.####") + " m per unit";
        }

        /// <summary>Meters per unit for a unit word ("cm", "centimetres", "inch"...), or 0 when it is not one.</summary>
        public static float FromWord(string word)
        {
            switch ((word ?? "").Trim().ToLowerInvariant())
            {
                case "m": case "meter": case "meters": case "metre": case "metres": return 1f;
                case "cm": case "centimeter": case "centimeters": case "centimetre": case "centimetres": return 0.01f;
                case "mm": case "millimeter": case "millimeters": case "millimetre": case "millimetres": return 0.001f;
                case "in": case "inch": case "inches": return 0.0254f;
                case "ft": case "foot": case "feet": return 0.3048f;
                default: return 0f;
            }
        }

        static SetupRules.UnitHint Make(float metersPerUnit, string source) =>
            new SetupRules.UnitHint { Factor = metersPerUnit, Text = $"{source} unit is {UnitName(metersPerUnit)}" };

        /// <summary>An FBX or other model imported by Unity's model importer. When Unity already applies the file's unit there is nothing to fix; the hint then only reports it.</summary>
        public static SetupRules.UnitHint ForImporter(ModelImporter importer)
        {
            if (importer == null) return default;
            float unit = importer.fileScale;
            if (unit <= 0f || Mathf.Approximately(unit, 1f)) return default;
            var h = Make(unit, "The model file's");
            if (importer.useFileScale) { h.Factor = 1f; h.Text += ", converted by Unity"; }
            return h;
        }

        /// <summary>glTF is in meters by definition; an exporter may still note another unit in extras ("unit", "units", "unitScale").</summary>
        public static SetupRules.UnitHint ForGltf(string absolutePath)
        {
            try
            {
                string json = ReadJson(absolutePath);
                if (json == null || !MiniJson.TryParse(json, out object root)) return default;
                foreach (var holder in new[] { MiniJson.At(root, "asset", "extras"), MiniJson.At(root, "extras") })
                {
                    if (holder == null) continue;
                    foreach (string key in new[] { "unit", "units", "unitName", "lengthUnit" })
                    {
                        float f = FromWord(MiniJson.Str(holder, key));
                        if (f > 0f) return Make(f, "The glTF's");
                    }
                    foreach (string key in new[] { "unitScale", "unit_scale", "metersPerUnit" })
                    {
                        double d = MiniJson.Num(holder, 0, key);
                        if (d > 0) return Make((float)d, "The glTF's");
                    }
                }
            }
            catch (Exception) { /* a file without readable extras has no hint */ }
            return default;
        }

        static string ReadJson(string path)
        {
            string ext = Path.GetExtension(path).ToLowerInvariant();
            if (ext == ".gltf") return new FileInfo(path).Length <= MaxJsonBytes ? File.ReadAllText(path) : null;
            if (ext != ".glb") return null;
            using (var f = File.OpenRead(path))
            {
                var head = new byte[20];
                if (f.Read(head, 0, 20) < 20 || BitConverter.ToUInt32(head, 0) != 0x46546C67 || BitConverter.ToUInt32(head, 16) != 0x4E4F534A) return null;
                int len = (int)BitConverter.ToUInt32(head, 12);
                if (len <= 0 || len > MaxJsonBytes) return null;
                var buf = new byte[len];
                int got = 0;
                while (got < len) { int n = f.Read(buf, got, len - got); if (n <= 0) return null; got += n; }
                return Encoding.UTF8.GetString(buf);
            }
        }
    }
}
