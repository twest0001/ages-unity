// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Rigvm.EditorTools
{
    /// <summary>The elements of a rig: add nulls, controls and curves under bones, and remove them.</summary>
    [AgesCapture(560, 640, Name = "rigvm-hierarchy")]
    public sealed class RigHierarchyWindow : AgesWindow
    {
        [SerializeField] RigHierarchyAsset asset;
        ListView _list;

        protected override string SystemName => "rigvm";
        protected override string SystemPackage => "com.twest.ages.rigvm";
        protected override string DocsUrl => "docs/systems/rigvm/EDITOR.md";

        [AgesTool("com.twest.ages.rigvm", "Rig Hierarchy", Description = "Bones, nulls, controls and curves of a rig.", Order = 60)]
        [MenuItem("Window/AGES/Rig Graph/Rig Hierarchy")]
        static void OpenMenu() => Open(Selection.activeObject as RigHierarchyAsset);

        public static void Open(RigHierarchyAsset target)
        {
            var window = GetWindow<RigHierarchyWindow>();
            window.titleContent = new GUIContent("Rig Hierarchy");
            if (target != null) window.asset = target;
            window.BuildInto(window.rootVisualElement);
        }

        protected override void BuildContent(VisualElement content)
        {
            var picker = new ObjectField("Hierarchy") { objectType = typeof(RigHierarchyAsset), value = asset };
            picker.RegisterValueChangedCallback(e => { asset = (RigHierarchyAsset)e.newValue; Refresh(); });
            content.Add(picker);

            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(() => Add(RigElementKind.Null)) { text = "Add Null" });
            buttons.Add(new Button(() => Add(RigElementKind.Control)) { text = "Add Control" });
            buttons.Add(new Button(() => Add(RigElementKind.Curve)) { text = "Add Curve" });
            buttons.Add(new Button(RemoveSelected) { text = "Remove" });
            content.Add(buttons);

            _list = new ListView
            {
                fixedItemHeight = 18,
                makeItem = () => new Label(),
                bindItem = (element, i) =>
                {
                    var e = asset.elements[i];
                    var label = (Label)element;
                    label.text = $"{e.name}  ({e.kind})";
                    label.style.paddingLeft = 4 + 12 * Depth(i);
                },
            };
            _list.style.flexGrow = 1;
            content.Add(_list);
        }

        protected override void OnRefresh()
        {
            if (_list == null) return;
            _list.itemsSource = asset != null ? asset.elements : new List<RigElement>();
            _list.Rebuild();
        }

        int Depth(int i)
        {
            int depth = 0;
            for (int p = asset.elements[i].parent; p >= 0 && p < i && depth < 64; i = p, p = asset.elements[p].parent) depth++;
            return depth;
        }

        // Appending keeps every parent index valid; the new element is a child of the selection.
        void Add(RigElementKind kind)
        {
            if (asset == null) return;
            Undo.RecordObject(asset, "Add rig element");
            int parent = kind == RigElementKind.Curve ? -1 : _list.selectedIndex;
            string name = kind.ToString();
            for (int n = 1; asset.elements.Exists(e => e.kind == kind && e.name == name); n++) name = kind.ToString() + n;
            asset.elements.Add(new RigElement
            {
                name = name,
                kind = kind,
                parent = parent,
                controlType = kind == RigElementKind.Control ? RigControlType.Position : RigControlType.None,
                rotation = Quaternion.identity,
                scale = Vector3.one,
            });
            Changed();
        }

        void RemoveSelected()
        {
            int removed = _list.selectedIndex;
            if (asset == null || removed < 0 || asset.elements[removed].kind == RigElementKind.Bone) return;
            Undo.RecordObject(asset, "Remove rig element");
            int grandparent = asset.elements[removed].parent;
            asset.elements.RemoveAt(removed);
            for (int i = removed; i < asset.elements.Count; i++)
            {
                var e = asset.elements[i];
                if (e.parent == removed) e.parent = grandparent;
                else if (e.parent > removed) e.parent--;
                asset.elements[i] = e;
            }
            _list.ClearSelection();
            Changed();
        }

        void Changed()
        {
            EditorUtility.SetDirty(asset);
            RigImport.Cook(asset);
            Refresh();
        }
    }
}
