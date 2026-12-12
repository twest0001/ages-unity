// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// What to do to models when they are imported: the first enabled rule whose folder
    /// and label match is applied. One asset per project.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Geometry Processing/Import Rules", fileName = "GeometryImportRules")]
    [Icon("Packages/com.twest.ages.geom/Editor/Icons/GeometryImportRules.png")]
    [HelpURL(GeometryDocs.Url)]
    public sealed class GeometryImportRules : ScriptableObject
    {
        [Serializable]
        public sealed class Rule
        {
            [Tooltip("Name of the rule, shown in the rule list.")]
            public string name = "Rule";
            [Tooltip("Turn the rule off to skip it without deleting it.")]
            public bool enabled = true;
            [Tooltip("Models in this folder (and below), e.g. Assets/Models. Empty: any folder.")]
            public string folder = "";
            [Tooltip("Models with this asset label. Empty: any label.")]
            public string label = "";
            [Tooltip("Operations run on every mesh of the model.")]
            public GeometryRecipe recipe;
            [Tooltip("Options for how imported meshes are read before the recipe runs.")]
            public ImportOptions importOptions;
            [Tooltip("Add an LODGroup with these simplified levels. Empty: none.")]
            public List<LodLevel> lods = new List<LodLevel>();

            public bool Matches(string assetPath, string[] labels)
            {
                if (!enabled || (string.IsNullOrEmpty(folder) && string.IsNullOrEmpty(label))) return false;
                if (!string.IsNullOrEmpty(folder) &&
                    !assetPath.StartsWith(folder.TrimEnd('/') + "/", StringComparison.OrdinalIgnoreCase))
                    return false;
                return string.IsNullOrEmpty(label) || (labels != null && Array.IndexOf(labels, label) >= 0);
            }
        }

        [Tooltip("Rules checked in order; the first one that matches a model is used.")]
        public List<Rule> rules = new List<Rule>();

        public Rule Match(string assetPath, string[] labels)
        {
            foreach (var rule in rules)
                if (rule != null && rule.Matches(assetPath, labels)) return rule;
            return null;
        }
    }
}
