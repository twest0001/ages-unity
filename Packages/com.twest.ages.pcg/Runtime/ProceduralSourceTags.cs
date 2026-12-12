// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>String tags on a source object; "get sources" nodes select by them.</summary>
    [AddComponentMenu("AGES/Procedural Graph/Source Tags")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralSourceTags.png")]
    public sealed class ProceduralSourceTags : MonoBehaviour
    {
        [AgesTag] public string[] tags = Array.Empty<string>();

        void OnValidate()
        {
            foreach (var source in GetComponents<ProceduralSource>()) source.MarkDirty();
        }
    }
}
