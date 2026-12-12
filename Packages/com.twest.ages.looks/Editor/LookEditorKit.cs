// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Storm;
using Ages.Storm.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Looks.Editor
{
    /// <summary>Shared editor helpers: default look files, adding the blender and marking house lights.</summary>
    public static class LookEditorKit
    {
        public const string Package = "com.twest.ages.looks";
        public const string System = "Storm Looks";
        public const string Docs = "Packages/com.twest.ages.looks/Documentation~/index.md";

        public static LookBlender FindBlender() => Object.FindAnyObjectByType<LookBlender>();

        /// <summary>Saves one preset per phase kind and a set that lists them, under Assets/AGES/Storm Looks/.</summary>
        public static LookSet CreateDefaultSet()
        {
            var tmp = LookDefaults.CreateSet();
            string folder = AgesPaths.Shared(System);
            var set = ScriptableObject.CreateInstance<LookSet>();
            foreach (var slot in tmp.slots)
            {
                string path = AgesPaths.Create(slot.preset, folder, slot.preset.name);
                set.slots.Add(new LookSlot { kind = slot.kind, preset = AssetDatabase.LoadAssetAtPath<LookPreset>(path) });
            }
            Object.DestroyImmediate(tmp);
            string setPath = AgesPaths.Create(set, folder, "Storm looks");
            return AssetDatabase.LoadAssetAtPath<LookSet>(setPath);
        }

        /// <summary>Makes sure every phase kind has a look in the set, adding the defaults for the missing ones.</summary>
        public static void FillMissing(LookSet set)
        {
            Undo.RecordObject(set, "Add default looks");
            string folder = AgesPaths.Shared(System);
            foreach (StormPhaseKind kind in global::System.Enum.GetValues(typeof(StormPhaseKind)))
            {
                int i = set.slots.FindIndex(s => s.kind == kind);
                if (i >= 0 && set.slots[i].preset != null) continue;
                var p = LookPreset.Create(LookDefaults.NameFor(kind), LookDefaults.For(kind));
                var asset = AssetDatabase.LoadAssetAtPath<LookPreset>(AgesPaths.Create(p, folder, p.name));
                var slot = new LookSlot { kind = kind, preset = asset };
                if (i >= 0) set.slots[i] = slot; else set.slots.Add(slot);
            }
            EditorUtility.SetDirty(set);
        }

        /// <summary>One Undo step: a Look Blender with the default looks and a Lights Restore, next to the storm director.</summary>
        public static LookBlender AddLooks()
        {
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Add Storm Looks");
            var b = FindBlender();
            if (b == null)
            {
                var d = StormEditorKit.FindDirector();
                GameObject go;
                if (d != null) go = d.gameObject;
                else
                {
                    go = new GameObject("Storm Looks");
                    Undo.RegisterCreatedObjectUndo(go, "Add Storm Looks");
                }
                b = Undo.AddComponent<LookBlender>(go);
            }
            if (b.looks == null) { Undo.RecordObject(b, "Add looks"); b.looks = CreateDefaultSet(); EditorUtility.SetDirty(b); }
            if (Object.FindAnyObjectByType<StormLightsRestore>() == null) Undo.AddComponent<StormLightsRestore>(b.gameObject);
            Selection.activeGameObject = b.gameObject;
            Undo.CollapseUndoOperations(group);
            return b;
        }

        /// <summary>Adds a House Light to every point and spot light that is not on one yet. Returns how many were added.</summary>
        public static int MarkHouseLights()
        {
            int group = Undo.GetCurrentGroup();
            int n = 0;
            foreach (var l in Object.FindObjectsByType<Light>(FindObjectsSortMode.None))
            {
                if (l.type != LightType.Point && l.type != LightType.Spot) continue;
                if (l.GetComponentInParent<StormHouseLight>() != null) continue;
                if (l.hideFlags != HideFlags.None) continue;
                Undo.AddComponent<StormHouseLight>(l.gameObject);
                n++;
            }
            Undo.SetCurrentGroupName("Add house lights");
            Undo.CollapseUndoOperations(group);
            return n;
        }

        public static int UnmarkedLightCount() =>
            Object.FindObjectsByType<Light>(FindObjectsSortMode.None)
                .Count(l => (l.type == LightType.Point || l.type == LightType.Spot) && l.hideFlags == HideFlags.None && l.GetComponentInParent<StormHouseLight>() == null);
    }

    /// <summary>
    /// Editor preview of a look or of the lights wave. Everything is put back before a save, a Play mode change,
    /// a script reload or a scene change, so a preview never ends up in a saved scene.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class LookPreview
    {
        static readonly List<LookBlender> s_Blenders = new List<LookBlender>();
        static readonly List<StormLightsRestore> s_Waves = new List<StormLightsRestore>();
        static double s_Last;
        static bool s_Hooked;

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            EditorSceneManager.sceneSaving += (_, __) => StopAll();
            EditorSceneManager.sceneClosing += (_, __) => StopAll();
            EditorSceneManager.sceneOpening += (_, __) => StopAll();
            AssemblyReloadEvents.beforeAssemblyReload += StopAll;
            EditorApplication.quitting += StopAll;
            EditorApplication.playModeStateChanged += _ => StopAll();
        }

        public static bool IsActive => s_Blenders.Count > 0 || s_Waves.Count > 0;

        public static void Look(LookBlender blender, LookValues values)
        {
            if (blender == null || Application.isPlaying) return;
            if (!s_Blenders.Contains(blender)) s_Blenders.Add(blender);
            blender.Apply(values);
            Repaint();
        }

        public static void PowerOut(StormLightsRestore wave)
        {
            if (wave == null) return;
            Track(wave);
            wave.PowerOut();
        }

        public static void Restore(StormLightsRestore wave)
        {
            if (wave == null) return;
            Track(wave);
            wave.BeginRestore();
        }

        static void Track(StormLightsRestore wave)
        {
            if (!s_Waves.Contains(wave)) s_Waves.Add(wave);
            s_Last = EditorApplication.timeSinceStartup;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        public static void StopAll()
        {
            EditorApplication.update -= Update;
            foreach (var b in s_Blenders) if (b != null) b.Restore();
            foreach (var w in s_Waves) if (w != null) w.ResetToPowered();
            s_Blenders.Clear();
            s_Waves.Clear();
        }

        static void Update()
        {
            double now = EditorApplication.timeSinceStartup;
            float dt = Mathf.Min(0.1f, (float)(now - s_Last));
            s_Last = now;
            foreach (var w in s_Waves) if (w != null) w.Tick(dt);
            Repaint();
        }

        static void Repaint()
        {
            EditorApplication.QueuePlayerLoopUpdate();
            SceneView.RepaintAll();
        }
    }
}
