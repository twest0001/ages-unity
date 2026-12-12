// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Sdf.Editor
{
    sealed class SdfBakerWindow : AgesWindow
    {
        protected override string SystemName => SdfSystem.Name;
        protected override string SystemPackage => SdfSystem.Package;
        protected override int RefreshMs => 500;

        readonly List<SdfMeshAsset> _assets = new List<SdfMeshAsset>();
        ScrollView _list;
        string _shown;

        [MenuItem("Window/AGES/Distance Fields/Baker")]
        static void Open() => GetWindow<SdfBakerWindow>("Distance Field Baker");

        protected override void BuildContent(VisualElement content)
        {
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            bar.Add(new Button(() => BakeWhere(onlyStale: true)) { text = "Bake all stale" });
            bar.Add(new Button(() => BakeWhere(onlyStale: false)) { text = "Bake all" });
            bar.Add(new Button(SdfBaker.CancelAll) { text = "Cancel" });
            content.Add(bar);
            content.Add(new Label("Drop meshes or prefabs here.") { name = "hint" });
            _list = new ScrollView();
            _list.style.flexGrow = 1;
            content.Add(_list);
            content.RegisterCallback<DragUpdatedEvent>(_ => DragAndDrop.visualMode = DragAndDropVisualMode.Copy);
            content.RegisterCallback<DragPerformEvent>(OnDrop);
            _shown = null;
        }

        void OnDrop(DragPerformEvent e)
        {
            DragAndDrop.AcceptDrag();
            SdfMenus.BeginBatch();
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (var o in DragAndDrop.objectReferences)
                {
                    if (o is Mesh mesh) SdfMenus.AssetFor(mesh);
                    else if (o is GameObject go)
                        foreach (var f in go.GetComponentsInChildren<MeshFilter>())
                            if (f.sharedMesh != null) SdfMenus.AssetFor(f.sharedMesh);
                }
            }
            finally
            {
                AssetDatabase.StopAssetEditing();
                SdfMenus.ReleaseIndex();
            }
        }

        void Find()
        {
            _assets.Clear();
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(SdfMeshAsset)))
            {
                var asset = AssetDatabase.LoadAssetAtPath<SdfMeshAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (asset != null) _assets.Add(asset);
            }
        }

        void BakeWhere(bool onlyStale)
        {
            Find();
            foreach (var a in _assets)
                if (!onlyStale || SdfBaker.IsStale(a)) SdfBaker.Enqueue(a);
        }

        protected override void OnRefresh()
        {
            Find();
            var state = "";
            foreach (var a in _assets) state += $"{a.name}:{a.Revision}:{a.HasData};";
            if (state == _shown) return;
            _shown = state;
            _list.Clear();
            foreach (var a in _assets)
            {
                var asset = a;
                var row = new Button(() => Selection.activeObject = asset)
                {
                    text = $"{asset.name}    {(asset.HasData ? $"{asset.Blob.Length / 1024} KiB" : "not baked")}",
                };
                _list.Add(row);
            }
        }
    }

    sealed class SdfDebuggerWindow : AgesWindow
    {
        protected override string SystemName => SdfSystem.Name;
        protected override string SystemPackage => SdfSystem.Package;
        protected override int RefreshMs => 250;

        Label _text;

        [MenuItem("Window/AGES/Distance Fields/Debugger")]
        static void Open() => GetWindow<SdfDebuggerWindow>("Distance Field Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _text = new Label();
            content.Add(_text);
        }

        // Atlas, page and clipmap statistics join this with the renderer (view_stats).
        protected override void OnRefresh()
        {
            var world = SdfWorld.Active;
            _text.text = world == null ? "No Distance Field World in the open scene."
                : $"Occluders: {SdfOccluder.All.Count}\nInstances registered: {world.InstanceCount}\nMeshes registered: {world.MeshCount}\n" +
                  (SdfSystem.Error ?? "");
        }
    }
}
