// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;

namespace Ages.Stream.Editor
{
    /// <summary>How a scene is split. Every field has a safe default for batch use.</summary>
    [Serializable]
    public sealed class SplitOptions
    {
        /// <summary>Output folder under Assets/; empty = the settings' folder.</summary>
        public string outputFolder = "";
        /// <summary>Proxy layer of units without a StreamGridOverride: index, -1 = none, -2 = the first one if any.</summary>
        public int defaultProxyLayer = -2;
        /// <summary>Adds the cell scenes to Build Settings. Writes ProjectSettings, so off by default.</summary>
        public bool registerInBuildSettings;
        public int maxObjectsPerCell = 500;
        public int maxVerticesPerCell = 1_000_000;
        /// <summary>Replaces the native generate/cook calls (tests).</summary>
        [NonSerialized] public ISplitBackend backend;
    }

    /// <summary>The offline half of the library, behind an interface so tests can run without it.</summary>
    public interface ISplitBackend
    {
        StreamGenerateOutput Generate(StreamGenerateInput input);
        byte[] Cook(AgesStreamGridDesc[] grids, AgesStreamLayerDesc[] layers, uint[] layerIndices,
                    AgesStreamCellDesc[] cells, AgesStreamProxyDesc[] proxies, uint flags);
    }

    /// <summary>The native ages_stream library.</summary>
    public sealed class NativeSplitBackend : ISplitBackend
    {
        public StreamGenerateOutput Generate(StreamGenerateInput input) => StreamingNative.Generate(input);

        public byte[] Cook(AgesStreamGridDesc[] grids, AgesStreamLayerDesc[] layers, uint[] layerIndices,
                           AgesStreamCellDesc[] cells, AgesStreamProxyDesc[] proxies, uint flags) =>
            StreamingNative.CookLayout(grids, layers, layerIndices, cells, proxies, flags);
    }

    public readonly struct SplitProgress
    {
        public readonly float fraction;
        public readonly string step;
        public SplitProgress(float fraction, string step) { this.fraction = fraction; this.step = step; }
    }

    /// <summary>What a split did. <see cref="Report"/> is also stored on the layout asset.</summary>
    public sealed class SplitResult
    {
        public bool success;
        public string layoutPath;
        public string persistentScenePath;
        public StreamingLayout layout;
        public int units, spatialUnits, cells, persistentUnits, proxies, clusters, references;
        public int scenesWritten, scenesUnchanged, scenesDeleted;
        /// <summary>The fullest cell: what the preview warns about.</summary>
        public int largestObjects;
        public long largestVertices;
        public readonly List<string> largestCellPaths = new List<string>();
        public double seconds;
        /// <summary>Warnings and errors, each with the object or asset they concern.</summary>
        public readonly List<AgesIssue> issues = new List<AgesIssue>();
        public string Report = "";
    }

    public sealed class SplitException : Exception
    {
        public SplitException(string message) : base(message) { }
    }
}
