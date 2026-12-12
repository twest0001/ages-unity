// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// A replay in the project (an imported .agrp file): its bytes, and what the importer
    /// found in them. Give it to a ReplayPlayer.
    /// </summary>
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayAsset.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] data = Array.Empty<byte>();
        [SerializeField, HideInInspector] ReplayDescription description;
        [SerializeField, HideInInspector] string error;

        public byte[] Bytes => data;
        /// <summary>Null when the file could not be read at import (see Error).</summary>
        public ReplayDescription Description => string.IsNullOrEmpty(error) ? description : null;
        public string Error => error;

        public void Initialize(byte[] bytes, ReplayDescription described, string failure)
        {
            data = bytes;
            description = described;
            error = failure;
        }
    }
}
