// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>
    /// The authored texture graph (.agtg). Parameters are blackboard Input variables, the textures a
    /// graph makes are Texture Output nodes, and the importer turns it into a TextureGraphAsset.
    /// </summary>
    [Graph(AssetExtension)]
    [Serializable]
    internal sealed class TextureGraphDocument : Graph
    {
        public const string AssetExtension = "agtg";

        [MenuItem("Assets/Create/AGES/Texture Graph/Texture Graph (node editor)")]
        static void Create() =>
            GraphDatabase.PromptInProjectBrowserToCreateNewAsset<TextureGraphDocument>("TextureGraph");

        // Parameters are the types the library takes as a graph parameter.
        protected override IEnumerable<Type> BuildAvailableVariableTypes(IReadOnlyCollection<Type> baseSupportedTypes) =>
            DataTypes.Constants.Where(t => DataTypes.LibraryType(t, out _) != 0 && t != typeof(Texture2D));

        protected override IEnumerable<Type> BuildAvailableConstantTypes(IReadOnlyCollection<Type> baseSupportedTypes) =>
            DataTypes.Constants;

        public override void OnGraphChanged(GraphLogger logger)
        {
            // Marks problems on the nodes while editing. Compiling needs the library; without it
            // the importer reports the reason once.
            ConvertResult converted;
            try { converted = GraphConverter.Convert(this); }
            catch (Exception e)
            {
                logger.LogWarning("The texture graph library is not available: " + e.Message, this);
                return;
            }
            foreach (var d in converted.Diagnose())
            {
                object context = d.node != null ? d.node : (object)this;
                if (d.error) logger.LogError(d.message, context);
                else logger.LogWarning(d.message, context);
            }
        }
    }
}
