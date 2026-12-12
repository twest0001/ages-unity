// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Gameplay.Editor
{
    /// <summary>The gameplay world that runs targeting, conditions and interactions; one per scene.</summary>
    [CustomEditor(typeof(AgesGameplayWorld)), CanEditMultipleObjects]
    public sealed class AgesGameplayWorldInspector : AgesInspector { }
}
