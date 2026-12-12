// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Ability.EditorTools
{
    /// <summary>The project's ability content and what the library says about it.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a cache, dropped on changes
    public static class AbilityProject
    {
        public static List<T> Find<T>() where T : Object =>
            AssetDatabase.FindAssets("t:" + typeof(T).Name)
                .Select(AssetDatabase.GUIDToAssetPath)
                .Distinct()
                .OrderBy(p => p, StringComparer.Ordinal)
                .Select(AssetDatabase.LoadAssetAtPath<T>)
                .Where(a => a != null)
                .ToList();

        public static List<AbilityAsset> Assets() => Find<AbilityAsset>();
        public static List<TagRegistry> Registries() => Find<TagRegistry>();
        public static List<CueLibrary> CueLibraries() => Find<CueLibrary>();

        /// <summary>One registry holding the union of the project's registries.</summary>
        public static TagRegistry MergedTags()
        {
            var merged = ScriptableObject.CreateInstance<TagRegistry>();
            merged.hideFlags = HideFlags.HideAndDontSave;
            foreach (var r in Registries())
            {
                merged.tags.AddRange(r.tags);
                if (!string.IsNullOrEmpty(r.cueRoot)) merged.cueRoot = r.cueRoot;
            }
            return merged;
        }

        public static CueLibrary MergedCues()
        {
            var merged = ScriptableObject.CreateInstance<CueLibrary>();
            merged.hideFlags = HideFlags.HideAndDontSave;
            foreach (var l in CueLibraries()) merged.handlers.AddRange(l.handlers);
            return merged;
        }

        /// <summary>A problem found by cooking or linking.</summary>
        public struct Problem
        {
            public AbilityAsset Asset;
            public string Message;
            public bool Error;
        }

        static readonly Regex s_Link = new Regex(@"link: asset (\d+): (.*)$");
        static List<Problem> s_Problems;

        /// <summary>Forget the last check; the next call links again.</summary>
        public static void Invalidate() => s_Problems = null;

        public static IReadOnlyList<Problem> Problems => s_Problems ?? (s_Problems = Link(Assets(), MergedTags(), MergedCues()));

        /// <summary>
        /// Cooks the assets, links them in the library and collects its reasons. Assets
        /// that do not cook are reported and left out, so the rest still gets checked.
        /// </summary>
        public static List<Problem> Link(IReadOnlyList<AbilityAsset> assets, TagRegistry tags, CueLibrary cues)
        {
            var problems = new List<Problem>();
            var good = new List<AbilityAsset>();
            foreach (var asset in assets)
            {
                try
                {
                    asset.Cook();
                    good.Add(asset);
                }
                catch (Exception e) { problems.Add(new Problem { Asset = asset, Message = e.Message, Error = true }); }
            }

            var byId = new Dictionary<ulong, AbilityAsset>();
            foreach (var asset in AssetStore.Closure(good)) byId[asset.Id] = asset;

            void OnLog(string text, string stack, LogType type)
            {
                if (!text.StartsWith("[ages:ability]", StringComparison.Ordinal)) return;
                var m = s_Link.Match(text);
                AbilityAsset asset = null;
                if (m.Success && ulong.TryParse(m.Groups[1].Value, out var id)) byId.TryGetValue(id, out asset);
                if (type == LogType.Log) return;
                problems.Add(new Problem
                {
                    Asset = asset, Error = type != LogType.Warning,
                    Message = Readable(asset, m.Success ? m.Groups[2].Value : text),
                });
            }

            Application.logMessageReceived += OnLog;
            try
            {
                // Dependencies that fail to cook make Add throw; the reasons are already listed.
                AssetStore.Add(good, tags, cues);
            }
            catch (Exception e)
            {
                if (problems.Count == 0) problems.Add(new Problem { Message = e.Message, Error = true });
            }
            finally { Application.logMessageReceived -= OnLog; }
            return problems;
        }

        static readonly Regex s_Id = new Regex(@"attribute in no schema (\d+)|tag #([0-9a-f]{8})");

        // The library names attributes and tags by id; put the name back and say which field holds it.
        static string Readable(AbilityAsset asset, string message)
        {
            var m = s_Id.Match(message);
            if (!m.Success) return message;
            bool attribute = m.Groups[1].Success;
            uint id = attribute ? uint.Parse(m.Groups[1].Value) : Convert.ToUInt32(m.Groups[2].Value, 16);
            // Attribute and tag ids hash differently.
            var (field, name) = FieldHolding(asset, id, attribute ? (Func<string, uint>)AgesCore.NameId : AgesTagId.Of);
            if (name == null) return attribute ? message : message.Replace(m.Value, "tag " + AssetStore.TagName(id));
            string named = attribute ? $"attribute '{name}' is in no schema" : "tag " + name;
            return field + ": " + message.Replace(m.Value, named);
        }

        static (string field, string name) FieldHolding(AbilityAsset asset, uint id, Func<string, uint> idOf)
        {
            if (asset == null) return (null, null);
            var property = new SerializedObject(asset).GetIterator();
            bool enter = true;
            while (property.Next(enter))
            {
                bool text = property.propertyType == SerializedPropertyType.String;
                enter = !text && property.name != "cooked";
                if (text && property.stringValue.Length > 0 && idOf(property.stringValue) == id)
                    return (property.propertyPath.Replace(".Array.data[", "["), property.stringValue);
            }
            return (null, null);
        }

        /// <summary>Issues of one asset, as an inspector shows them.</summary>
        public static IEnumerable<AgesIssue> IssuesOf(AbilityAsset asset)
        {
            foreach (var p in Problems)
                if (p.Asset == asset)
                    yield return p.Error ? AgesIssue.Error(p.Message, asset) : AgesIssue.Warning(p.Message, asset);
        }
    }

    /// <summary>Cooks on save and re-checks shortly after an asset is edited.</summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // subscribes once
    sealed class AbilityCookHooks : AssetModificationProcessor
    {
        static bool s_Queued;

        static AbilityCookHooks()
        {
            AbilityAsset.Validated += _ => Queue();
            EditorApplication.projectChanged += AbilityProject.Invalidate;
            Undo.undoRedoPerformed += AbilityProject.Invalidate;
        }

        static void Queue()
        {
            AbilityProject.Invalidate();
            if (s_Queued) return;
            s_Queued = true;
            EditorApplication.delayCall += () => s_Queued = false;
        }

        static string[] OnWillSaveAssets(string[] paths)
        {
            foreach (var path in paths)
            {
                var asset = AssetDatabase.LoadAssetAtPath<AbilityAsset>(path);
                if (asset == null) continue;
                // The error is kept on the asset and shown by its inspector.
                try { asset.Cook(); }
                catch (Exception e) { Debug.LogWarning($"{path}: {e.Message}", asset); }
            }
            return paths;
        }
    }
}
