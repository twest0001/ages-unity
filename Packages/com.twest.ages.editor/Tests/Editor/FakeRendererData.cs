// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.EditorKit.Tests
{
    /// <summary>Stands in for a URP renderer data asset: the same two serialized lists.</summary>
    internal sealed class FakeRendererData : ScriptableObject
    {
        [SerializeField] List<ScriptableObject> m_RendererFeatures = new List<ScriptableObject>();
        [SerializeField] List<long> m_RendererFeatureMap = new List<long>();
        public int FeatureCount => m_RendererFeatures.Count;
    }
}
