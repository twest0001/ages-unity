// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Ability.EditorTools
{
    /// <summary>Brings tags, curves, initial attribute values and clip events in from files.</summary>
    public static class Importers
    {
        // ---- tags ------------------------------------------------------------

        static readonly Regex s_Ini = new Regex(@"^\s*\+?GameplayTagList\s*=\s*\(\s*Tag\s*=\s*""([^""]*)""(?:.*?DevComment\s*=\s*""([^""]*)"")?");

        /// <summary>Tags from a plain list, "+GameplayTagList=(Tag=...)" ini lines, or CSV with the tag in the first column.</summary>
        public static List<(string name, string comment)> ParseTags(string text)
        {
            var result = new List<(string, string)>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var raw in text.Split('\n'))
            {
                string line = raw.Trim().TrimStart('﻿');
                if (line.Length == 0 || line.StartsWith(";") || line.StartsWith("#") || line.StartsWith("//") || line.StartsWith("[")) continue;
                string name, comment = "";
                var ini = s_Ini.Match(line);
                if (ini.Success)
                {
                    name = ini.Groups[1].Value;
                    comment = ini.Groups[2].Value;
                }
                else
                {
                    var cells = Csv(line);
                    // Table exports lead with a row name; the tag is the column called Tag.
                    name = cells[0].Trim();
                    if (cells.Count > 1) comment = cells[1].Trim();
                    if (name.Equals("Tag", StringComparison.OrdinalIgnoreCase) || name.Equals("---") ||
                        name.Equals("Name", StringComparison.OrdinalIgnoreCase)) continue;
                }
                if (Regex.IsMatch(name, @"^[A-Za-z0-9_\-]+(\.[A-Za-z0-9_\-]+)*$") && seen.Add(name)) result.Add((name, comment));
            }
            return result;
        }

        public static int AddTags(TagRegistry registry, IEnumerable<(string name, string comment)> tags)
        {
            var have = new HashSet<string>(registry.tags.Select(t => t.name), StringComparer.OrdinalIgnoreCase);
            var add = tags.Where(t => have.Add(t.name)).ToList();
            if (add.Count == 0) return 0;
            AgesUndo.Modify(registry, "Import tags", () =>
            {
                foreach (var (name, comment) in add) registry.tags.Add(new TagRegistry.Tag { name = name, comment = comment });
            });
            registry.NotifyChanged();
            return add.Count;
        }

        internal static void Tags(TagRegistry registry, Action done = null)
        {
            if (registry == null)
            {
                Debug.LogWarning("Pick a tag registry first");
                return;
            }
            string path = EditorUtility.OpenFilePanel("Import tags", "", "ini,txt,csv");
            if (string.IsNullOrEmpty(path)) return;
            Debug.Log($"Imported {AddTags(registry, ParseTags(File.ReadAllText(path)))} new tags into {registry.name}", registry);
            done?.Invoke();
        }

        // ---- curves ----------------------------------------------------------

        static List<string> Csv(string line)
        {
            var cells = new List<string>();
            var cell = new System.Text.StringBuilder();
            bool quoted = false;
            for (int i = 0; i < line.Length; i++)
            {
                char c = line[i];
                if (quoted && c == '"' && i + 1 < line.Length && line[i + 1] == '"') { cell.Append('"'); i++; }
                else if (c == '"') quoted = !quoted;
                else if (c == ',' && !quoted) { cells.Add(cell.ToString()); cell.Length = 0; }
                else cell.Append(c);
            }
            cells.Add(cell.ToString());
            return cells;
        }

        static float Number(string s) => float.Parse(s.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture);

        /// <summary>"Name,1,2,..." CSV: a row per name, a linear key per level.</summary>
        public static List<(string name, List<Vector2> keys)> ParseCurveCsv(string text)
        {
            var lines = text.Split('\n').Select(l => l.Trim().TrimStart('﻿')).Where(l => l.Length > 0).ToList();
            if (lines.Count < 2) throw new FormatException("a curve CSV needs a header line (Name,1,2,...) and at least one row");
            var levels = Csv(lines[0]).Skip(1).Select(Number).ToList();
            var rows = new List<(string, List<Vector2>)>();
            foreach (var line in lines.Skip(1))
            {
                var cells = Csv(line);
                var keys = new List<Vector2>();
                for (int i = 1; i < cells.Count && i <= levels.Count; i++)
                    if (cells[i].Trim().Length > 0) keys.Add(new Vector2(levels[i - 1], Number(cells[i])));
                rows.Add((cells[0].Trim(), keys.OrderBy(k => k.x).ToList()));
            }
            return rows;
        }

        /// <summary>A JSON array of flat objects: [{"Name":"Heal","1":10,"5":60}, ...].</summary>
        public static List<(string name, List<Vector2> keys)> ParseCurveJson(string text)
        {
            var rows = new List<(string, List<Vector2>)>();
            foreach (Match obj in Regex.Matches(text, @"\{([^{}]*)\}"))
            {
                string name = null;
                var keys = new List<Vector2>();
                foreach (Match pair in Regex.Matches(obj.Groups[1].Value, @"""([^""]*)""\s*:\s*(""[^""]*""|[^,\s]+)"))
                {
                    string key = pair.Groups[1].Value, value = pair.Groups[2].Value.Trim('"');
                    if (key == "Name" || key == "name") name = value;
                    else if (float.TryParse(key, NumberStyles.Float, CultureInfo.InvariantCulture, out var level))
                        keys.Add(new Vector2(level, Number(value)));
                }
                if (name != null) rows.Add((name, keys.OrderBy(k => k.x).ToList()));
            }
            if (rows.Count == 0) throw new FormatException("no rows with a \"Name\" found");
            return rows;
        }

        static AnimationCurve Linear(List<Vector2> keys)
        {
            var curve = new AnimationCurve(keys.Select(k => new Keyframe(k.x, k.y)).ToArray());
            for (int i = 0; i < curve.length; i++)
            {
                AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
            }
            return curve;
        }

        public static void SetRows(CurveTable table, IEnumerable<(string name, List<Vector2> keys)> rows)
        {
            AgesUndo.Modify(table, "Import curves", () =>
            {
                foreach (var (name, keys) in rows)
                {
                    var row = new CurveTable.Row { name = name, curve = Linear(keys) };
                    int at = table.rows.FindIndex(r => r.name == name);
                    if (at < 0) table.rows.Add(row);
                    else table.rows[at] = row;
                }
            });
            AbilityProject.Invalidate();
        }

        public static void ImportCurves(CurveTable table, string path)
        {
            string text = File.ReadAllText(path);
            SetRows(table, path.EndsWith(".json", StringComparison.OrdinalIgnoreCase) ? ParseCurveJson(text) : ParseCurveCsv(text));
        }

        internal static void CurveTable(CurveTable table)
        {
            string path = EditorUtility.OpenFilePanel("Import curve rows", "", "csv,json");
            if (string.IsNullOrEmpty(path)) return;
            try { ImportCurves(table, path); }
            catch (Exception e) { Debug.LogError($"{path}: {e.Message}", table); }
        }

        // ---- attribute initial values ----------------------------------------

        /// <summary>
        /// "Attribute,Value" sets defaults; "Attribute,1,2,..." puts a curve per
        /// attribute in <paramref name="curves"/> and scales the defaults by it.
        /// </summary>
        public static void ApplyAttributeCsv(AttributeSchema schema, string text, CurveTable curves)
        {
            var rows = ParseCurveCsvOrValues(text, out bool levelled);
            if (levelled && curves == null) throw new InvalidOperationException("values per level need a curve table");
            if (levelled)
                SetRows(curves, rows.Select(r => ($"{schema.name}.{r.name}", r.keys)));
            AgesUndo.Modify(schema, "Import attribute values", () =>
            {
                foreach (var (name, keys) in rows)
                {
                    int at = schema.IndexOf(name);
                    var attribute = at < 0 ? new AttributeSchema.Attribute { name = name } : schema.attributes[at];
                    attribute.defaultValue = levelled
                        ? new Scalable(1) { table = curves, row = $"{schema.name}.{name}" }
                        : new Scalable(keys.Count > 0 ? keys[0].y : 0);
                    if (at < 0) schema.attributes.Add(attribute);
                    else schema.attributes[at] = attribute;
                }
            });
            AbilityProject.Invalidate();
        }

        static List<(string name, List<Vector2> keys)> ParseCurveCsvOrValues(string text, out bool levelled)
        {
            var lines = text.Split('\n').Select(l => l.Trim().TrimStart('﻿')).Where(l => l.Length > 0).ToList();
            levelled = !(lines.Count > 0 && Csv(lines[0]).Count == 2 && Csv(lines[0])[1].Trim().Equals("Value", StringComparison.OrdinalIgnoreCase));
            if (levelled) return ParseCurveCsv(text);
            return lines.Skip(1).Select(l =>
            {
                var cells = Csv(l);
                return (cells[0].Trim(), new List<Vector2> { new Vector2(1, Number(cells[1])) });
            }).ToList();
        }

        internal static void AttributeInitCsv(AttributeSchema schema)
        {
            string path = EditorUtility.OpenFilePanel("Import initial attribute values", "", "csv");
            if (string.IsNullOrEmpty(path)) return;
            try
            {
                string text = File.ReadAllText(path);
                ParseCurveCsvOrValues(text, out bool levelled);
                CurveTable curves = null;
                if (levelled)
                {
                    string at = Path.ChangeExtension(AssetDatabase.GetAssetPath(schema), null) + "Curves.asset";
                    curves = AssetDatabase.LoadAssetAtPath<CurveTable>(at);
                    if (curves == null)
                    {
                        curves = ScriptableObject.CreateInstance<CurveTable>();
                        AssetDatabase.CreateAsset(curves, at);
                        AgesUndo.Created(curves, "Create attribute curves");
                    }
                }
                ApplyAttributeCsv(schema, text, curves);
                AssetDatabase.SaveAssets();
            }
            catch (Exception e) { Debug.LogError($"{path}: {e.Message}", schema); }
        }

        // ---- animation events ------------------------------------------------

        /// <summary>Problems with the AbilityEvent calls of a clip.</summary>
        public static IEnumerable<string> CheckClip(AnimationClip clip, ISet<string> knownTags)
        {
            foreach (var e in AnimationUtility.GetAnimationEvents(clip))
            {
                if (e.functionName != AbilityAnimationEvents.FunctionName) continue;
                string command = e.stringParameter ?? "";
                string tag = command.StartsWith(AbilityAnimationEvents.EventPrefix, StringComparison.Ordinal)
                    ? command.Substring(AbilityAnimationEvents.EventPrefix.Length)
                    : command.StartsWith(AbilityAnimationEvents.CuePrefix, StringComparison.Ordinal)
                        ? command.Substring(AbilityAnimationEvents.CuePrefix.Length) : null;
                if (tag == null) yield return $"{clip.name} at {e.time:0.00}s: '{command}' needs an event: or cue: prefix";
                else if (!knownTags.Contains(tag)) yield return $"{clip.name} at {e.time:0.00}s: tag '{tag}' is not in a registry";
            }
        }

        public static ISet<string> KnownTags() =>
            new HashSet<string>(AgesTagSources.All().Select(t => t.Name), StringComparer.OrdinalIgnoreCase);

        internal static void ScanClips(GameObject root)
        {
            var animator = root.GetComponentInChildren<Animator>();
            if (animator == null || animator.runtimeAnimatorController == null)
            {
                Debug.LogWarning($"{root.name} has no animator controller", root);
                return;
            }
            var known = KnownTags();
            var problems = animator.runtimeAnimatorController.animationClips.Distinct().SelectMany(c => CheckClip(c, known)).ToList();
            foreach (var p in problems) Debug.LogWarning(p, root);
            Debug.Log($"{root.name}: {problems.Count} problems in clip events", root);
        }

        // ---- menus -----------------------------------------------------------

        [MenuItem("Tools/AGES/Abilities/Import Tags…")]
        static void TagsMenu() => Tags(Selection.activeObject as TagRegistry ?? AbilityProject.Registries().FirstOrDefault());

        [MenuItem("Tools/AGES/Abilities/Import Curve Table…")]
        static void CurvesMenu()
        {
            var table = Selection.activeObject as CurveTable;
            if (table == null)
            {
                Debug.LogWarning("Select a Curve Table asset first (Assets > Create > AGES > Abilities > Curve Table)");
                return;
            }
            CurveTable(table);
        }
    }
}
