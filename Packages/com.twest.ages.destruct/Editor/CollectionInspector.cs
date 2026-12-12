// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    /// <summary>
    /// A destructible mesh: source, fracture recipe and cook settings, a Fracture
    /// button and the build state. With Rebuild While Editing on, a change to the
    /// recipe or settings fractures again after a short pause, so destructibles in the
    /// scene (which show their pieces outside Play mode) follow the edit.
    /// </summary>
    [CustomEditor(typeof(DestructCollectionAsset)), CanEditMultipleObjects]
    sealed class CollectionInspector : AgesInspector
    {
        const string LivePref = "Ages.Destruct.RebuildWhileEditing";
        string _error;
        Label _state;
        string _builtKey;
        IVisualElementScheduledItem _pending;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            _state = new Label();
            _state.AddToClassList("ages-muted");
            body.Add(_state);
            var live = new Toggle("Rebuild While Editing")
            {
                value = EditorPrefs.GetBool(LivePref, false),
                tooltip = "Fracture again a moment after each change to the recipe or settings; destructibles in the scene show the new pieces (use Preview Explode on them to see the cuts)",
            };
            live.RegisterValueChangedCallback(e => EditorPrefs.SetBool(LivePref, e.newValue));
            body.Add(live);
            var fracture = new Button(FractureAll) { text = "Fracture" };
            body.Add(fracture);
            _builtKey = Key();
            body.TrackSerializedObjectValue(serializedObject, _ => ScheduleRebuild(body));
            RefreshState();
        }

        // What a build depends on, to skip rebuilding for changes the build itself made.
        string Key()
        {
            var a = (DestructCollectionAsset)target;
            var parts = "";
            if (a.parts != null) foreach (var p in a.parts) parts += JsonUtility.ToJson(p);
            return (a.sourceMesh ? AssetDatabase.GetAssetPath(a.sourceMesh) + a.sourceMesh.name : "") + JsonUtility.ToJson(a.recipe) + JsonUtility.ToJson(a.settings) + parts;
        }

        void ScheduleRebuild(VisualElement body)
        {
            if (!EditorPrefs.GetBool(LivePref, false) || Application.isPlaying || targets.Length != 1) return;
            var asset = (DestructCollectionAsset)target;
            if (!asset.sourceMesh || Key() == _builtKey) return;
            _pending?.Pause();
            _pending = body.schedule.Execute(() =>
            {
                if (Key() == _builtKey) return;
                FractureAll();
                SceneView.RepaintAll();
            }).StartingIn(400);
        }

        void FractureAll()
        {
            foreach (var t in targets)
            {
                var asset = (DestructCollectionAsset)t;
                try
                {
                    CollectionBuilder.Build(asset);
                    _error = null;
                    if (asset == target) _builtKey = Key();
                }
                catch (Exception e)
                {
                    _error = e.Message;
                    Debug.LogException(e, asset);
                }
            }
            RefreshState();
            Revalidate();
        }

        void RefreshState()
        {
            var asset = (DestructCollectionAsset)target;
            _state.text = asset.IsBuilt ? $"Built: {asset.nodeCount} pieces and clusters" : "Not built";
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (DestructCollectionAsset)target;
            if (!asset.sourceMesh) yield return AgesIssue.Error("Assign a source mesh to fracture: drag a mesh into Source Mesh.", asset).At("sourceMesh");
            else if (!asset.IsBuilt) yield return AgesIssue.Warning("Not built: press Fracture.", asset)
                .WithFix("Fracture", () => CollectionBuilder.Build(asset));
            if (!string.IsNullOrEmpty(_error)) yield return AgesIssue.Error(_error, asset);
        }

        [MenuItem("GameObject/AGES/Destruction/Destructible", false, 10)]
        static void CreateDestructible(MenuCommand command)
        {
            var go = new GameObject("Destructible");
            go.AddComponent<AgesDestructible>().collection = Selection.activeObject as DestructCollectionAsset;
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Destructible");
            Selection.activeGameObject = go;
        }
    }

    /// <summary>A radial blast; the radius is a Scene handle and Fire works in Play mode.</summary>
    [CustomEditor(typeof(AgesDestructionField)), CanEditMultipleObjects]
    public sealed class AgesDestructionFieldInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var fire = new Button(() => { foreach (var t in targets) ((AgesDestructionField)t).Fire(); }) { text = "Fire" };
            fire.SetEnabled(Application.isPlaying);
            fire.tooltip = "Play mode: apply the blast to every destruction world now";
            body.Add(fire);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesDestructionField)target;
            if (f.radius <= 0f) yield return AgesIssue.Error("Radius is zero: the blast reaches nothing.", f).At("radius")
                .WithFix("Set radius to 1 m", () => AgesUndo.Modify(f, "Set blast radius", () => f.radius = 1f));
            if (f.strain <= 0f && f.impulse <= 0f) yield return AgesIssue.Warning("No strain and no impulse: the blast does nothing. Raise Strain or Impulse above zero.", f).At("strain");
        }

        void OnSceneGUI()
        {
            var f = target as AgesDestructionField;
            if (!f) return;
            Handles.color = new Color(1f, 0.5f, 0.1f, 0.9f);
            EditorGUI.BeginChangeCheck();
            float r = Handles.RadiusHandle(Quaternion.identity, f.transform.position, f.radius);
            if (EditorGUI.EndChangeCheck())
            {
                Undo.RecordObject(f, "Edit blast radius");
                f.radius = Mathf.Max(0f, r);
                EditorUtility.SetDirty(f);
            }
        }
    }
}
