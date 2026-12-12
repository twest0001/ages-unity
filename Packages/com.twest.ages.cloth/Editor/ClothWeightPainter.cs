// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cloth.EditorTools
{
    /// <summary>
    /// Paints the weight maps of a cloth asset in the SceneView, on the reference-pose sim
    /// mesh placed at the selected cloth. Left drag paints; Shift smooths.
    /// </summary>
    public sealed class ClothWeightPainter : AgesWindow
    {
        enum Mirror { None = -1, X = 0, Y = 1, Z = 2 }

        AgesClothAsset _asset;
        Transform _anchor;
        int _lod;
        int _target = AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE;
        float _value = 0.5f, _strength = 0.5f, _radius = 0.15f, _gradientEnd;
        Mirror _mirror = Mirror.None;
        bool _painting;
        List<int>[] _neighbours;
        ClothSimLod _neighboursFor;
        Label _info;

        [MenuItem("Window/AGES/Cloth/Weight Painter")]
        [AgesTool(ClothSystem.Package, "Weight Painter", Description = "Paint max distance, backstop and stiffness maps", Order = 2)]
        public static void Open() => Open((Selection.activeGameObject ? Selection.activeGameObject.GetComponent<AgesCloth>() : null));

        public static void Open(AgesCloth cloth)
        {
            var window = GetWindow<ClothWeightPainter>();
            window.titleContent = new GUIContent("Cloth Weights");
            if (cloth)
            {
                window._asset = cloth.asset;
                window._anchor = cloth.transform;
                window.rootVisualElement.Clear();
                window.CreateGUI();
            }
        }

        protected override string Title => "Cloth Weights";
        protected override string SystemName => ClothSystem.Name;
        protected override string SystemPackage => ClothSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.cloth/Documentation~/index.md";

        void OnEnable() => SceneView.duringSceneGui += OnScene;
        void OnDisable() => SceneView.duringSceneGui -= OnScene;

        ClothSimLod Lod => _asset && _asset.lods.Count > 0 ? _asset.lods[Mathf.Clamp(_lod, 0, _asset.lods.Count - 1)] : null;

        protected override void BuildContent(VisualElement content)
        {
            var asset = new ObjectField("Cloth asset") { objectType = typeof(AgesClothAsset), value = _asset };
            asset.RegisterValueChangedCallback(e => _asset = e.newValue as AgesClothAsset);
            content.Add(asset);
            var anchor = new ObjectField("Show at") { objectType = typeof(Transform), value = _anchor };
            anchor.RegisterValueChangedCallback(e => _anchor = e.newValue as Transform);
            content.Add(anchor);
            var lod = new IntegerField("Sim LOD") { value = _lod };
            lod.RegisterValueChangedCallback(e => _lod = e.newValue);
            content.Add(lod);

            var names = new List<string>();
            int index = 0;
            for (int i = 0; i < ClothPaint.Targets.Length; i++)
            {
                names.Add(ClothPaint.Targets[i].name);
                if (ClothPaint.Targets[i].target == _target) index = i;
            }
            var target = new DropdownField("Map", names, index);
            target.RegisterValueChangedCallback(_ => _target = ClothPaint.Targets[target.index].target);
            content.Add(target);

            content.Add(Float("Value", _value, v => _value = v, "Metres for distance maps, 0..1 otherwise"));
            content.Add(Float("Strength", _strength, v => _strength = v, "How far one stroke step moves towards the value"));
            content.Add(Float("Brush radius", _radius, v => _radius = v, "Metres"));
            content.Add(Float("Gradient end value", _gradientEnd, v => _gradientEnd = v, "Value at the bottom of a gradient fill"));
            var mirror = new EnumField("Mirror", _mirror);
            mirror.RegisterValueChangedCallback(e => _mirror = (Mirror)e.newValue);
            content.Add(mirror);
            var paint = new Toggle("Paint in Scene view") { value = _painting };
            paint.RegisterValueChangedCallback(e =>
            {
                _painting = e.newValue;
                SceneView.RepaintAll();
            });
            content.Add(paint);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => Edit("Fill cloth map", l => ClothPaint.Fill(l, _target, _value))) { text = "Fill" });
            row.Add(new Button(() => Edit("Smooth cloth map", l => ClothPaint.Smooth(l, _target, _strength))) { text = "Smooth" });
            row.Add(new Button(() => Edit("Gradient cloth map", TopToBottom)) { text = "Gradient (top to bottom)" });
            row.Add(new Button(() =>
            {
                if (_asset) AgesClothValidator.CookAndSave(_asset);
            }) { text = "Cook" });
            content.Add(row);
            _info = new Label("Vertices below 1 mm of max distance stay with the skeleton (shown white).");
            _info.AddToClassList("ages-muted");
            _info.AddToClassList("ages-wrap-text");
            content.Add(_info);
        }

        static FloatField Float(string label, float value, System.Action<float> set, string tooltip)
        {
            var f = new FloatField(label) { value = value, tooltip = tooltip };
            f.RegisterValueChangedCallback(e => set(e.newValue));
            return f;
        }

        void TopToBottom(ClothSimLod lod)
        {
            if (lod.VertexCount == 0) return;
            var bounds = new Bounds(lod.positions[0], Vector3.zero);
            foreach (var p in lod.positions) bounds.Encapsulate(p);
            ClothPaint.Gradient(lod, _target, new Vector3(bounds.center.x, bounds.max.y, bounds.center.z), _value,
                new Vector3(bounds.center.x, bounds.min.y, bounds.center.z), _gradientEnd);
        }

        void Edit(string name, System.Action<ClothSimLod> edit)
        {
            var lod = Lod;
            if (lod == null) return;
            Undo.RecordObject(_asset, name);
            edit(lod);
            EditorUtility.SetDirty(_asset);
            SceneView.RepaintAll();
        }

        void OnScene(SceneView view)
        {
            var lod = Lod;
            if (!_painting || lod == null || lod.VertexCount == 0) return;
            var matrix = _anchor ? _anchor.localToWorldMatrix : Matrix4x4.identity;
            var map = lod.FindMap(_target);
            bool distance = ClothPaint.IsDistance(_target);
            float max = distance ? 1e-6f : 1;
            if (distance && map != null)
                foreach (float v in map.values)
                    max = Mathf.Max(max, v);

            var e = Event.current;
            if (e.type == EventType.Repaint)
            {
                using (new Handles.DrawingScope(matrix))
                {
                    for (int t = 0; t + 2 < lod.triangles.Length; t += 3)
                    {
                        Handles.color = new Color(1, 1, 1, 0.15f);
                        Handles.DrawLine(lod.positions[lod.triangles[t]], lod.positions[lod.triangles[t + 1]]);
                        Handles.DrawLine(lod.positions[lod.triangles[t + 1]], lod.positions[lod.triangles[t + 2]]);
                        Handles.DrawLine(lod.positions[lod.triangles[t + 2]], lod.positions[lod.triangles[t]]);
                    }
                    for (int i = 0; i < lod.VertexCount; i++)
                    {
                        float v = map != null && i < map.values.Length ? map.values[i] : 0;
                        // 5.9: a max distance below 0.1 cm makes the particle kinematic.
                        Handles.color = _target == AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE && v < 0.001f
                            ? Color.white
                            : Color.HSVToRGB((1 - Mathf.Clamp01(v / max)) * 0.66f, 1, 1);
                        float size = HandleUtility.GetHandleSize(lod.positions[i]) * 0.025f;
                        Handles.DotHandleCap(0, lod.positions[i], Quaternion.identity, size, EventType.Repaint);
                    }
                }
            }

            int id = GUIUtility.GetControlID(FocusType.Passive);
            if (e.type == EventType.Layout) HandleUtility.AddDefaultControl(id);

            // The brush sits on the sim vertex nearest to the mouse.
            var ray = HandleUtility.GUIPointToWorldRay(e.mousePosition);
            int nearest = -1;
            float best = float.MaxValue;
            for (int i = 0; i < lod.VertexCount; i++)
            {
                var w = matrix.MultiplyPoint3x4(lod.positions[i]);
                float along = Vector3.Dot(w - ray.origin, ray.direction);
                if (along <= 0) continue;
                float off = (w - ray.GetPoint(along)).magnitude;
                // Among vertices under the cursor, the front one wins.
                float score = off + along * 1e-4f;
                if (score < best)
                {
                    best = score;
                    nearest = i;
                }
            }
            if (nearest < 0 || best > _radius * 2) return;
            var center = lod.positions[nearest];
            using (new Handles.DrawingScope(Color.yellow, matrix))
                Handles.DrawWireDisc(center, matrix.inverse.MultiplyVector(view.camera.transform.forward).normalized, _radius);

            if ((e.type == EventType.MouseDown || e.type == EventType.MouseDrag) && e.button == 0 && !e.alt)
            {
                Undo.RecordObject(_asset, "Paint cloth weights");
                if (e.shift)
                {
                    var mask = new float[lod.VertexCount];
                    ClothPaint.Falloff(lod, center, _radius, mask, (int)_mirror);
                    if (_neighboursFor != lod)
                    {
                        _neighbours = ClothPaint.Neighbours(lod);
                        _neighboursFor = lod;
                    }
                    ClothPaint.Smooth(lod, _target, _strength, mask, _neighbours);
                }
                else ClothPaint.Brush(lod, _target, center, _radius, _value, _strength, (int)_mirror);
                EditorUtility.SetDirty(_asset);
                GUIUtility.hotControl = id;
                e.Use();
            }
            else if (e.type == EventType.MouseUp && GUIUtility.hotControl == id)
            {
                GUIUtility.hotControl = 0;
                e.Use();
            }
            if (e.type == EventType.MouseMove) view.Repaint();
        }
    }
}
