// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    [CustomEditor(typeof(AgesCollider), true)]
    [CanEditMultipleObjects]
    public sealed class AgesColliderEditor : PhysicsInspector
    {
        const string EditKey = "Ages.Physics.EditShape";

        readonly BoxBoundsHandle _box = new BoxBoundsHandle();
        readonly SphereBoundsHandle _sphere = new SphereBoundsHandle();
        readonly CapsuleBoundsHandle _capsule = new CapsuleBoundsHandle();

        static bool EditShape
        {
            get => SessionState.GetBool(EditKey, false);
            set => SessionState.SetBool(EditKey, value);
        }

        protected override void BuildFields(VisualElement body)
        {
            var collider = (AgesCollider)target;
            if (collider is AgesBoxCollider || collider is AgesSphereCollider || collider is AgesCapsuleCollider)
            {
                var edit = new Toggle("Edit shape in Scene") { value = EditShape, tooltip = "Drag the amber handles to resize." };
                edit.RegisterValueChangedCallback(e =>
                {
                    EditShape = e.newValue;
                    SceneView.RepaintAll();
                });
                body.Add(edit);
            }

            var shape = new AgesSection("Shape", "AgesCollider.Shape");
            body.Add(shape);
            switch (collider)
            {
                case AgesBoxCollider _: shape.Add(Field("center")); shape.Add(Field("size")); break;
                case AgesSphereCollider _: shape.Add(Field("center")); shape.Add(Field("radius")); break;
                case AgesCapsuleCollider _:
                    shape.Add(Field("center")); shape.Add(Field("radius")); shape.Add(Field("height")); shape.Add(Field("direction"));
                    break;
                case AgesConvexCollider _:
                    shape.Add(Field("mesh")); shape.Add(Field("cooked")); shape.Add(Field("margin")); shape.Add(Field("center"));
                    break;
                case AgesMeshCollider _:
                    shape.Add(Field("mesh")); shape.Add(Field("cooked")); shape.Add(Field("submeshMaterials")); shape.Add(Field("center"));
                    break;
                case AgesTerrainCollider _:
                    shape.Add(Field("terrain")); shape.Add(Field("cooked")); shape.Add(Field("layerMaterials")); shape.Add(Field("center"));
                    break;
            }

            var surface = new AgesSection("Surface and filtering", "AgesCollider.Surface");
            body.Add(surface);
            surface.Add(Field("material"));
            surface.Add(PresetField());
            surface.Add(Field("isTrigger"));
            var advanced = new AgesSection("Advanced", "AgesCollider.Advanced", false);
            body.Add(advanced);
            foreach (var p in new[] { "simulate", "queryable", "contactEvents", "contributesMass" }) advanced.Add(Field(p));

            if (collider is AgesConvexCollider || collider is AgesMeshCollider || collider is AgesTerrainCollider)
                body.Add(CookStatus(collider));
        }

        VisualElement PresetField()
        {
            var property = serializedObject.FindProperty("preset");
            var world = Object.FindAnyObjectByType<AgesPhysicsWorld>();
            var settings = world != null ? world.Settings : AgesCollisionSettings.ProjectDefault;
            var names = new List<string> { "" };
            names.AddRange(settings != null ? settings.presets.Select(p => p.name)
                                            : new[] { "BlockAll", "PhysicsBody", "WorldDynamic", "Character", "OverlapAll", "NoCollision" });
            if (!names.Contains(property.stringValue)) names.Add(property.stringValue);
            var field = new PopupField<string>("Preset", names, Mathf.Max(0, names.IndexOf(property.stringValue)),
                v => string.IsNullOrEmpty(v) ? "Default (by layer)" : v, v => string.IsNullOrEmpty(v) ? "Default (by layer)" : v)
            {
                tooltip = "What the shape blocks and overlaps. Edit presets in the collision settings asset.",
                showMixedValue = property.hasMultipleDifferentValues,
            };
            field.AddToClassList(BaseField<string>.alignedFieldUssClassName);
            field.RegisterValueChangedCallback(e =>
            {
                serializedObject.Update();
                property.stringValue = e.newValue;
                serializedObject.ApplyModifiedProperties();
            });
            field.TrackPropertyValue(property, p => field.SetValueWithoutNotify(p.stringValue));
            return field;
        }

        VisualElement CookStatus(AgesCollider collider)
        {
            var view = new CookStatusView(() => CookFor(collider));
            void Refresh()
            {
                if (collider == null) return;
                var asset = Asset(collider);
                if (asset == null) view.Set(0, 0, null, false, null);
                else view.Set(asset.Blob?.Length ?? 0, asset.ContentHash,
                              asset.IsCooked ? asset.CookedAt.ToUniversalTime() : (System.DateTime?)null, asset.IsStale, asset.CookError);
            }
            view.schedule.Execute(Refresh).Every(1000);
            Refresh();
            var box = new VisualElement();
            box.Add(view);
            var note = new Label("Without a cooked asset the shape is cooked when first used. Cook to save one (required for unreadable meshes in builds).");
            note.AddToClassList("ages-muted");
            note.AddToClassList("ages-wrap-text");
            box.Add(note);
            return box;
        }

        static AgesGeometryAsset Asset(AgesCollider c) => c switch
        {
            AgesConvexCollider x => x.cooked,
            AgesMeshCollider x => x.cooked,
            AgesTerrainCollider x => x.cooked,
            _ => null,
        };

        void CookFor(AgesCollider collider)
        {
            var asset = Asset(collider);
            if (asset == null) asset = PhysicsCooking.CreateAssetFor(collider);
            else
            {
                asset.Cook();
                AssetDatabase.SaveAssetIfDirty(asset);
            }
            Revalidate();
        }

        void OnSceneGUI()
        {
            if (!EditShape) return;
            var c = (AgesCollider)target;
            var t = c.transform;
            var s = t.lossyScale.Abs();
            Handles.color = PhysicsStyles.Accent;
            switch (c)
            {
                case AgesBoxCollider box:
                    using (new Handles.DrawingScope(Matrix4x4.TRS(t.TransformPoint(box.center), t.rotation, Vector3.one)))
                    {
                        _box.center = Vector3.zero;
                        _box.size = Vector3.Scale(box.size, s);
                        _box.SetColor(PhysicsStyles.Accent);
                        EditorGUI.BeginChangeCheck();
                        _box.DrawHandle();
                        if (EditorGUI.EndChangeCheck())
                        {
                            AgesUndo.Record(box, "Edit AGES Box Collider");
                            var offset = t.InverseTransformVector(t.rotation * _box.center);
                            box.center += offset;
                            box.size = new Vector3(_box.size.x / Mathf.Max(s.x, 1e-5f), _box.size.y / Mathf.Max(s.y, 1e-5f),
                                                   _box.size.z / Mathf.Max(s.z, 1e-5f));
                            AgesUndo.Changed(box);
                            box.Refresh();
                        }
                    }
                    break;
                case AgesSphereCollider sphere:
                    using (new Handles.DrawingScope(Matrix4x4.TRS(t.TransformPoint(sphere.center), t.rotation, Vector3.one)))
                    {
                        float scale = Mathf.Max(s.x, s.y, s.z, 1e-5f);
                        _sphere.center = Vector3.zero;
                        _sphere.radius = sphere.radius * scale;
                        _sphere.SetColor(PhysicsStyles.Accent);
                        EditorGUI.BeginChangeCheck();
                        _sphere.DrawHandle();
                        if (EditorGUI.EndChangeCheck())
                        {
                            AgesUndo.Record(sphere, "Edit AGES Sphere Collider");
                            sphere.radius = _sphere.radius / scale;
                            AgesUndo.Changed(sphere);
                            sphere.Refresh();
                        }
                    }
                    break;
                case AgesCapsuleCollider capsule:
                    using (new Handles.DrawingScope(Matrix4x4.TRS(t.TransformPoint(capsule.center), t.rotation, Vector3.one)))
                    {
                        capsule.WorldSize(out float r, out float half);
                        _capsule.center = Vector3.zero;
                        _capsule.heightAxis = capsule.direction == AgesCapsuleCollider.Axis.X ? CapsuleBoundsHandle.HeightAxis.X
                            : capsule.direction == AgesCapsuleCollider.Axis.Y ? CapsuleBoundsHandle.HeightAxis.Y : CapsuleBoundsHandle.HeightAxis.Z;
                        _capsule.radius = r;
                        _capsule.height = 2 * (half + r);
                        _capsule.SetColor(PhysicsStyles.Accent);
                        EditorGUI.BeginChangeCheck();
                        _capsule.DrawHandle();
                        if (EditorGUI.EndChangeCheck())
                        {
                            int d = (int)capsule.direction;
                            float radial = Mathf.Max(s[(d + 1) % 3], s[(d + 2) % 3], 1e-5f);
                            AgesUndo.Record(capsule, "Edit AGES Capsule Collider");
                            capsule.radius = _capsule.radius / radial;
                            capsule.height = _capsule.height / Mathf.Max(s[d], 1e-5f);
                            AgesUndo.Changed(capsule);
                            capsule.Refresh();
                        }
                    }
                    break;
            }
        }
    }
}
