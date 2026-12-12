// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;

namespace Ages.Stream.Editor.Validation
{
    /// <summary>What <see cref="StreamingDemoValidator"/> runs: a generated world to split and fly through.</summary>
    public sealed class StreamingDemo
    {
        public SceneAsset source;
        public StreamingSettings settings;
        /// <summary>Starts Unloaded; the validator switches it on and off.</summary>
        public StreamLayer eventLayer;
        /// <summary>Starts Activated under <see cref="eventLayer"/>.</summary>
        public StreamLayer nightLayer;
        /// <summary>Folder the demo may write to.</summary>
        public string folder;
        /// <summary>Seconds at which the flythrough passes the layered objects.</summary>
        public float layerTime;
    }

    /// <summary>Implemented by a sample's editor assembly. The package does not depend on the sample.</summary>
    public interface IStreamingDemo
    {
        /// <summary>Writes the demo assets and source scene. The same seed gives the same world.</summary>
        StreamingDemo Generate();

        /// <summary>Places the demo's moving source at `time` seconds.</summary>
        void Move(UnityEngine.SceneManagement.Scene persistent, float time);
    }
}
