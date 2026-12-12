// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.GraphToolkit.Editor;
using UnityEditor;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>Port type of audio connections.</summary>
    [Serializable]
    public struct AudioSignal { }

    /// <summary>Port type of trigger connections.</summary>
    [Serializable]
    public struct TriggerSignal { }

    /// <summary>
    /// The authored audio graph (.agesaudiograph). Parameters are blackboard Input
    /// variables, values the game reads are Output variables, and Local variables
    /// carry values between blocks. The importer turns it into an AgesAudioGraph.
    /// </summary>
    [Graph(AssetExtension, GraphOptions.SupportsSubgraphs)]
    [Serializable]
    internal sealed class AudioGraphAsset : Graph
    {
        public const string AssetExtension = "agesaudiograph";

        [MenuItem("Assets/Create/AGES/Audio Graph/Audio Graph")]
        static void Create() => GraphDatabase.PromptInProjectBrowserToCreateNewAsset<AudioGraphAsset>("AudioGraph");

        protected override IEnumerable<Type> BuildAvailableVariableTypes(IReadOnlyCollection<Type> baseSupportedTypes) =>
            DataTypes.Authorable;

        protected override IEnumerable<Type> BuildAvailableConstantTypes(IReadOnlyCollection<Type> baseSupportedTypes) =>
            DataTypes.Constants;

        public override void OnGraphChanged(GraphLogger logger)
        {
            // Marks problems on the nodes while editing. Compiling needs the library;
            // without it the importer reports the reason once.
            OpCatalog catalog;
            try { catalog = OpCatalog.Current; }
            catch (Exception e)
            {
                logger.LogWarning("The audio library is not available: " + e.Message, this);
                return;
            }

            var converted = GraphConverter.Convert(this, catalog);
            var result = GraphCompiler.Compile(converted.document, catalog);
            foreach (var d in converted.diagnostics) Log(logger, converted, d);
            foreach (var d in result.diagnostics) Log(logger, converted, d);
        }

        void Log(GraphLogger logger, GraphConverter.Result converted, GraphDiagnostic d)
        {
            object context = d.Subject != null && converted.TryGetNode(d.Subject, out var node) ? node : (object)this;
            if (d.Severity == DiagnosticSeverity.Error) logger.LogError(d.Message, context);
            else logger.LogWarning(d.Message, context);
        }
    }
}
