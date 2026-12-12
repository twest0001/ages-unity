// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Anim.EditorTools
{
    [CustomEditor(typeof(AgesBoneMask))]
    [CanEditMultipleObjects]
    public sealed class AgesBoneMaskEditor : CookedAssetEditor
    {
        ListView _list;
        readonly List<int> _bones = new List<int>();

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("skeleton"));
            body.Add(Field("avatarMask", "From Avatar Mask"));
            var section = new AgesSection("Weights", "anim.mask.weights");
            _list = new ListView
            {
                fixedItemHeight = 20, style = { maxHeight = 360 }, itemsSource = _bones,
                makeItem = () =>
                {
                    var slider = new Slider(0, 1) { showInputField = true };
                    slider.RegisterValueChangedCallback(e => SetWeight((int)slider.userData, e.newValue));
                    return slider;
                },
                bindItem = (element, i) =>
                {
                    var m = (AgesBoneMask)target;
                    var slider = (Slider)element;
                    slider.userData = i;
                    slider.label = m.skeleton.boneNames[i];
                    slider.SetValueWithoutNotify(i < m.weights.Length ? m.weights[i] : 0);
                    slider.SetEnabled(m.avatarMask == null);
                },
            };
            section.Add(_list);
            body.Add(section);
            body.schedule.Execute(Fill).Every(500);
            Fill();
        }

        void Fill()
        {
            var m = target as AgesBoneMask;
            int n = m != null && m.skeleton != null ? m.skeleton.BoneCount : 0;
            if (_list == null || n == _bones.Count) return;
            _bones.Clear();
            for (int i = 0; i < n; i++) _bones.Add(i);
            _list.Rebuild();
        }

        void SetWeight(int bone, float value)
        {
            var m = (AgesBoneMask)target;
            AgesUndo.Record(m, "Set Bone Weight");
            if (m.weights.Length != m.skeleton.BoneCount) Array.Resize(ref m.weights, m.skeleton.BoneCount);
            m.weights[bone] = value;
            AgesUndo.Changed(m);
        }

        protected override void OnCooked()
        {
            _bones.Clear();
            Fill();
        }

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var m = (AgesBoneMask)asset;
            if (m.skeleton == null) yield return AgesIssue.Error("Choose the Skeleton the mask is for.", m).WithAssignOrCreateAsset<AgesSkeleton>(m, "skeleton");
        }
    }
}
