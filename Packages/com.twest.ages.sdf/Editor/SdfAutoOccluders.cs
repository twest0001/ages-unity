// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Automatic occluders: while a Distance Field World has Automatic Occluders on, every static mesh
// renderer of the open scenes gets a baked distance field and an occluder, and new objects are
// picked up as they appear. Incremental and never blocking: changes are queued per object, wait until edits stop (1 s),
// are de-duplicated, and run a few milliseconds per editor update; assets are written in one asset-editing batch per
// slice, and the bakes run in the background (SdfBaker) with one progress entry.
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Sdf.Editor
{
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class SdfAutoOccluders
    {
        /// <summary>Per-object work, debounced and time-sliced. Public so tests can drive it.</summary>
        public static readonly AgesWorkQueue Queue = new AgesWorkQueue("Distance field occluders")
        {
            SliceScope = () => AgesUndo.Group("Add distance field occluders"),
        };

        static readonly HashSet<EntityId> s_Self = new HashSet<EntityId>(); // objects this queue just changed
        static readonly List<MeshFilter> s_Buffer = new List<MeshFilter>();
        static double s_ActiveCheckedAt = -1;
        static bool s_Active;

        static SdfAutoOccluders()
        {
            ObjectChangeEvents.changesPublished += OnChanges;
            Queue.Finished += () => { s_Self.Clear(); SdfMenus.ReleaseIndex(); };
            UnityEditor.SceneManagement.EditorSceneManager.sceneOpened += (_, __) => ScanOpenScenes();
            AgesBackground.RegisterBuilder("Distance field occluders", () => SyncAll());
        }

        /// <summary>
        /// Gives every qualifying mesh of the open scenes an occluder, now, with a progress bar (an explicit command).
        /// Returns how many were added.
        /// </summary>
        public static int SyncAll()
        {
            Queue.Cancel();
            int before = CountOccluders();
            QueueAll();
            Queue.RunAll();
            SdfMenus.ReleaseIndex();
            return CountOccluders() - before;
        }

        static int CountOccluders() => Object.FindObjectsByType<SdfOccluder>(FindObjectsInactive.Exclude).Length;

        static void QueueAll()
        {
            foreach (var filter in Object.FindObjectsByType<MeshFilter>(FindObjectsInactive.Exclude))
                if (Qualifies(filter)) Notify(filter.gameObject);
        }

        /// <summary>Queues a look at every qualifying mesh of the open scenes (a scene was opened).</summary>
        static void ScanOpenScenes()
        {
            if (!Active(true)) return;
            QueueAll();
        }

        /// <summary>Forgets the cached check for an automatic world (tests create worlds and ask at once).</summary>
        public static void ResetCache() => s_ActiveCheckedAt = -1;

        /// <summary>Tells the queue that an object was created or changed. Cheap: nothing is read until edits stop.</summary>
        public static void Notify(GameObject go)
        {
            if (go == null) return;
            var id = go.GetEntityId();
            Queue.Add(id.ToString(), () => Process(id));
        }

        static bool Qualifies(MeshFilter filter)
        {
            var go = filter.gameObject;
            return filter.sharedMesh != null && go.isStatic && go.activeInHierarchy && (go.hideFlags & HideFlags.DontSave) == 0 &&
                   go.TryGetComponent<MeshRenderer>(out var r) && r.enabled && !filter.TryGetComponent<SdfOccluder>(out _);
        }

        static bool Active(bool fresh = false)
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode || EditorApplication.isCompiling) return false;
            double now = EditorApplication.timeSinceStartup;
            if (fresh || now - s_ActiveCheckedAt > 0.25)
            {
                var world = Object.FindAnyObjectByType<SdfWorld>(FindObjectsInactive.Exclude);
                s_Active = world != null && world.AutomaticOccluders;
                s_ActiveCheckedAt = now;
            }
            return s_Active;
        }

        static void Process(EntityId id)
        {
            if (!Active() || !(EditorUtility.EntityIdToObject(id) is GameObject go)) return;
            SdfMenus.BeginBatch();
            s_Buffer.Clear();
            go.GetComponentsInChildren(false, s_Buffer);
            foreach (var filter in s_Buffer)
                if (Qualifies(filter) && SdfMenus.AddOccluder(filter) != null) s_Self.Add(filter.gameObject.GetEntityId());
            s_Buffer.Clear();
        }

        static void Pending(EntityId id)
        {
            if (s_Self.Remove(id)) return; // our own AddComponent coming back
            if (EditorUtility.EntityIdToObject(id) is GameObject go) Notify(go);
        }

        static void OnChanges(ref ObjectChangeEventStream stream)
        {
            if (!Active()) return;
            for (int i = 0; i < stream.length; i++)
            {
                switch (stream.GetEventType(i))
                {
                    case ObjectChangeKind.CreateGameObjectHierarchy:
                        stream.GetCreateGameObjectHierarchyEvent(i, out var created);
                        Pending(created.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructure:
                        stream.GetChangeGameObjectStructureEvent(i, out var structure);
                        Pending(structure.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructureHierarchy:
                        stream.GetChangeGameObjectStructureHierarchyEvent(i, out var hierarchy);
                        Pending(hierarchy.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectOrComponentProperties:
                        stream.GetChangeGameObjectOrComponentPropertiesEvent(i, out var props);
                        var target = EditorUtility.EntityIdToObject(props.entityId);
                        if (target is Component c && c != null) Pending(c.gameObject.GetEntityId());
                        else if (target is GameObject g) Pending(g.GetEntityId());
                        break;
                }
            }
        }
    }
}
