// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Automatic occluders: while a Distance Field World has Automatic Occluders on, every static mesh
// renderer of the open scenes gets a baked distance field and an occluder, and new objects are
// picked up as they appear. Incremental: only the objects the editor reports as changed are looked at.
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Sdf.Editor
{
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    static class SdfAutoOccluders
    {
        static readonly HashSet<EntityId> s_Pending = new HashSet<EntityId>();
        static readonly List<MeshFilter> s_Buffer = new List<MeshFilter>();
        static bool s_FullScan;
        static double s_Due;

        static SdfAutoOccluders()
        {
            ObjectChangeEvents.changesPublished += OnChanges;
            EditorApplication.update += Tick;
            UnityEditor.SceneManagement.EditorSceneManager.sceneOpened += (_, __) => s_FullScan = true;
        }

        /// <summary>Gives every qualifying mesh of the open scenes an occluder. Returns how many were added.</summary>
        public static int SyncAll()
        {
            int added = 0;
            using (Ages.EditorKit.AgesUndo.Group("Add distance field occluders"))
                foreach (var filter in Object.FindObjectsByType<MeshFilter>(FindObjectsInactive.Exclude))
                    if (Qualifies(filter) && SdfMenus.AddOccluder(filter) != null) added++;
            return added;
        }

        static bool Qualifies(MeshFilter filter)
        {
            var go = filter.gameObject;
            return filter.sharedMesh != null && go.isStatic && go.activeInHierarchy && (go.hideFlags & HideFlags.DontSave) == 0 &&
                   go.TryGetComponent<MeshRenderer>(out var r) && r.enabled && !filter.TryGetComponent<SdfOccluder>(out _);
        }

        static bool Active()
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode || EditorApplication.isCompiling) return false;
            var world = Object.FindAnyObjectByType<SdfWorld>(FindObjectsInactive.Exclude);
            return world != null && world.AutomaticOccluders;
        }

        static void OnChanges(ref ObjectChangeEventStream stream)
        {
            for (int i = 0; i < stream.length; i++)
            {
                switch (stream.GetEventType(i))
                {
                    case ObjectChangeKind.CreateGameObjectHierarchy:
                        stream.GetCreateGameObjectHierarchyEvent(i, out var created);
                        s_Pending.Add(created.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructure:
                        stream.GetChangeGameObjectStructureEvent(i, out var structure);
                        s_Pending.Add(structure.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructureHierarchy:
                        stream.GetChangeGameObjectStructureHierarchyEvent(i, out var hierarchy);
                        s_Pending.Add(hierarchy.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectOrComponentProperties:
                        stream.GetChangeGameObjectOrComponentPropertiesEvent(i, out var props);
                        var target = EditorUtility.EntityIdToObject(props.entityId);
                        if (target is Component c && c != null) s_Pending.Add(c.gameObject.GetEntityId());
                        else if (target is GameObject g) s_Pending.Add(g.GetEntityId());
                        break;
                }
            }
            if (s_Pending.Count > 0) s_Due = EditorApplication.timeSinceStartup + 0.5; // let a drag or a paste settle
        }

        static void Tick()
        {
            if ((s_Pending.Count == 0 && !s_FullScan) || EditorApplication.timeSinceStartup < s_Due) return;
            if (!Active()) { s_Pending.Clear(); s_FullScan = false; return; }
            if (s_FullScan)
            {
                s_FullScan = false;
                s_Pending.Clear();
                SyncAll();
                return;
            }
            var ids = new List<EntityId>(s_Pending);
            s_Pending.Clear();
            using (Ages.EditorKit.AgesUndo.Group("Add distance field occluders"))
                foreach (var id in ids)
                {
                    if (!(EditorUtility.EntityIdToObject(id) is GameObject go)) continue;
                    s_Buffer.Clear();
                    go.GetComponentsInChildren(false, s_Buffer);
                    foreach (var filter in s_Buffer)
                        if (Qualifies(filter)) SdfMenus.AddOccluder(filter);
                }
            s_Buffer.Clear();
        }
    }
}
