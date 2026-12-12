// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using Ages.Gi.Sdf;
using UnityEditor;

namespace Ages.Gi.Editor.SdfBridge
{
    [CustomEditor(typeof(AgesGiSdfBridge)), CanEditMultipleObjects]
    public sealed class AgesGiSdfBridgeEditor : AgesInspector
    {
    }
}
