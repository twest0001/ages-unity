// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>
    /// Undo, dirtying and prefab-override recording in one place, for edits that don't go
    /// through SerializedObject (tools, handles, fix actions). docs/EDITOR-UX.md section 6.
    /// </summary>
    public static class AgesUndo
    {
        /// <summary>Call before changing <paramref name="target"/> directly.</summary>
        public static void Record(Object target, string actionName) => Undo.RecordObject(target, actionName);

        /// <summary>Call after changing <paramref name="target"/> directly.</summary>
        public static void Changed(Object target)
        {
            EditorUtility.SetDirty(target);
            if (PrefabUtility.IsPartOfPrefabInstance(target))
                PrefabUtility.RecordPrefabInstancePropertyModifications(target);
        }

        /// <summary>Record, apply the change, then mark dirty and record prefab overrides.</summary>
        public static void Modify(Object target, string actionName, Action change)
        {
            Record(target, actionName);
            change();
            Changed(target);
        }

        public static void Created(Object created, string actionName) => Undo.RegisterCreatedObjectUndo(created, actionName);

        /// <summary>using (AgesUndo.Group("Split Scene")) { ... } makes one Ctrl+Z undo it all.</summary>
        public static IDisposable Group(string actionName)
        {
            Undo.IncrementCurrentGroup();
            Undo.SetCurrentGroupName(actionName);
            return new GroupScope(Undo.GetCurrentGroup());
        }

        sealed class GroupScope : IDisposable
        {
            readonly int _group;
            public GroupScope(int group) => _group = group;
            public void Dispose() => Undo.CollapseUndoOperations(_group);
        }
    }
}
