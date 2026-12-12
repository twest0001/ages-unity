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
    /// <summary>A destructible mesh: source, fracture recipe and cook settings, a Fracture button and the build state.</summary>
    [CustomEditor(typeof(DestructCollectionAsset)), CanEditMultipleObjects]
    sealed class CollectionInspector : AgesInspector
    {
        string _error;
        Label _state;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            _state = new Label();
            _state.AddToClassList("ages-muted");
            body.Add(_state);
            var fracture = new Button(FractureAll) { text = "Fracture" };
            body.Add(fracture);
            RefreshState();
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
