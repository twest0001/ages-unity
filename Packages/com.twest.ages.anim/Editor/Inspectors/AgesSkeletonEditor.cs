// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Anim.EditorTools
{
    [CustomEditor(typeof(AgesSkeleton))]
    [CanEditMultipleObjects]
    public sealed class AgesSkeletonEditor : CookedAssetEditor
    {
        ListView _list;
        readonly List<int> _shown = new List<int>();
        string _filter = "";

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("source", "Model"));
            body.Add(Field("avatar"));

            var section = new AgesSection("Bones", "anim.skeleton.bones");
            var search = new ToolbarSearchField();
            search.RegisterValueChangedCallback(e => { _filter = e.newValue; Fill(); });
            section.Add(search);
            _list = new ListView
            {
                fixedItemHeight = 18, style = { maxHeight = 320 }, itemsSource = _shown,
                makeItem = () => { var l = new Label(); l.AddToClassList("ages-mono"); return l; },
                bindItem = (e, i) =>
                {
                    var s = (AgesSkeleton)target;
                    int bone = _shown[i];
                    int depth = 0;
                    for (int p = s.parents[bone]; p >= 0; p = s.parents[p]) depth++;
                    ((Label)e).text = $"{bone,4}  {new string(' ', depth * 2)}{s.boneNames[bone]}";
                },
            };
            section.Add(_list);
            body.Add(section);
            Fill();
        }

        protected override void OnCooked() => Fill();

        void Fill()
        {
            if (_list == null) return;
            var s = (AgesSkeleton)target;
            _shown.Clear();
            for (int i = 0; i < s.BoneCount; i++)
                if (string.IsNullOrEmpty(_filter) || s.boneNames[i].IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0)
                    _shown.Add(i);
            _list.Rebuild();
        }

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var s = (AgesSkeleton)asset;
            if (s.source == null)
                yield return AgesIssue.Error("Drop a model prefab or hierarchy root into Model.", s).At("source");
            if (s.avatar != null && !s.avatar.isValid)
                yield return AgesIssue.Error("The avatar is not valid: select the model asset, open its Rig tab and fix the avatar there.", s.avatar).At("avatar");
        }

        public override bool HasPreviewGUI() => targets.Length == 1 && ((AgesSkeleton)target).BoneCount > 0;
        public override GUIContent GetPreviewTitle() => new GUIContent("Reference pose");

        Vector2 _orbit = new Vector2(30, -10);

        public override void OnPreviewGUI(Rect rect, GUIStyle background)
        {
            var s = (AgesSkeleton)target;
            var e = Event.current;
            if (e.type == EventType.MouseDrag && rect.Contains(e.mousePosition))
            {
                _orbit += e.delta * 0.7f;
                e.Use();
                Repaint();
            }
            if (e.type != EventType.Repaint) return;
            var model = new Vector3[s.BoneCount];
            var rotation = new Quaternion[s.BoneCount];
            var bounds = new Bounds();
            for (int i = 0; i < s.BoneCount; i++)
            {
                int p = s.parents[i];
                var r = s.restPose[i];
                model[i] = p < 0 ? r.position : model[p] + rotation[p] * Vector3.Scale(r.position, r.scale);
                rotation[i] = p < 0 ? r.rotation : rotation[p] * r.rotation;
                if (i == 1) bounds = new Bounds(model[i], Vector3.zero);
                else if (i > 1) bounds.Encapsulate(model[i]);
            }
            var view = Quaternion.Euler(_orbit.y, _orbit.x, 0);
            float scale = Mathf.Min(rect.width, rect.height) * 0.9f / Mathf.Max(0.01f, bounds.size.magnitude);
            Vector3 Project(Vector3 v)
            {
                var q = view * (v - bounds.center);
                return new Vector3(rect.center.x + q.x * scale, rect.center.y - q.y * scale);
            }
            Handles.BeginGUI();
            Handles.color = new Color(0.55f, 0.8f, 1f);
            for (int i = 1; i < s.BoneCount; i++)
                if (s.parents[i] > 0) Handles.DrawAAPolyLine(2f, Project(model[s.parents[i]]), Project(model[i]));
            Handles.EndGUI();
        }
    }
}
