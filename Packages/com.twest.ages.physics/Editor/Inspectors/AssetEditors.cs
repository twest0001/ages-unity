// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    [CustomEditor(typeof(AgesPhysicsMaterial))]
    [CanEditMultipleObjects]
    public sealed class AgesPhysicsMaterialEditor : PhysicsInspector
    {
        protected override string BannerText => "Used by AGES colliders only (not by Unity's colliders).";

        protected override void BuildFields(VisualElement body)
        {
            Section(body, "Surface", true, "friction", "staticFriction", "restitution", "surfaceType");
            Section(body, "Mass", true, "density");
            Section(body, "Combining", false, "frictionCombine", "restitutionCombine");
            Section(body, "Drag and sleep", false, "linearDrag", "angularDrag", "sleepLinearThreshold", "sleepAngularThreshold",
                    "sleepCounterThreshold", "baseFrictionImpulse");
        }
    }

    [CustomEditor(typeof(AgesGeometryAsset))]
    [CanEditMultipleObjects]
    public sealed class AgesGeometryAssetEditor : PhysicsInspector
    {
        protected override string BannerText => null;

        protected override void BuildFields(VisualElement body)
        {
            Section(body, "Source", true, "kind", "sourceMesh", "sourceTerrain", "margin", "noSimplify");
            var asset = (AgesGeometryAsset)target;
            var view = new CookStatusView(() =>
            {
                foreach (AgesGeometryAsset a in targets)
                {
                    a.Cook();
                    AssetDatabase.SaveAssetIfDirty(a);
                }
                Revalidate();
            });
            body.Add(view);
            void Refresh()
            {
                if (asset == null) return;
                view.Set(asset.Blob?.Length ?? 0, asset.ContentHash,
                         asset.IsCooked ? asset.CookedAt.ToUniversalTime() : (System.DateTime?)null, asset.IsStale, asset.CookError);
            }
            view.schedule.Execute(Refresh).Every(1000);
            Refresh();
            Readout(body, stats =>
            {
                if (asset == null || !asset.IsCooked) return;
                if (!PhysicsCooking.TryInfo(asset, out var info)) return;
                stats.Set("Vertices", info.vertex_count.ToString());
                stats.Set(asset.kind == AgesGeometryKind.HeightField ? "Cells" : "Faces", info.face_count.ToString());
                stats.Set("Bounds", $"{(info.bounds_max.ToUnity() - info.bounds_min.ToUnity()):F2} m");
                if (asset.kind == AgesGeometryKind.Convex)
                {
                    stats.Set("Volume", $"{info.volume:F4} m³");
                    stats.Set("Margin", $"{info.margin:F4} m");
                }
            });
        }
    }

    [CustomEditor(typeof(AgesCollisionSettings))]
    public sealed class AgesCollisionSettingsEditor : PhysicsInspector
    {
        protected override string BannerText => "Collision channels and presets of the AGES world (Unity's layer matrix is separate).";

        VisualElement _matrix, _channels;

        protected override void BuildFields(VisualElement body)
        {
            var settings = (AgesCollisionSettings)target;
            var import = new Button(() =>
            {
                AgesUndo.Record(settings, "Import Unity Layers");
                int n = settings.ImportUnityLayers();
                AgesUndo.Changed(settings);
                serializedObject.Update();
                Rebuild(settings);
                Debug.Log($"[ages:phys] imported {n} Unity layers into '{settings.name}'", settings);
            }) { text = "Import from Unity layers", tooltip = "One channel and preset per Unity layer, from the physics layer collision matrix." };
            body.Add(import);

            var channels = new AgesSection("Channels (64)", "AgesCollisionSettings.Channels", false);
            _channels = new VisualElement();
            channels.Add(_channels);
            body.Add(channels);

            var matrix = new AgesSection("Response matrix", "AgesCollisionSettings.Matrix");
            var hint = new Label("Rows are presets, columns are channels. Click to cycle Block → Overlap → Ignore. " +
                                 "Two shapes collide only when each blocks the other's channel.");
            hint.AddToClassList("ages-muted");
            hint.AddToClassList("ages-wrap-text");
            matrix.Add(hint);
            var scroll = new ScrollView(ScrollViewMode.Horizontal);
            _matrix = new VisualElement();
            scroll.Add(_matrix);
            matrix.Add(scroll);
            body.Add(matrix);

            var presets = new AgesSection("Presets and layer defaults", "AgesCollisionSettings.Presets", false);
            presets.Add(Field("presets"));
            presets.Add(Field("layerPresets", "Preset per Unity layer"));
            body.Add(presets);
            body.TrackPropertyValue(serializedObject.FindProperty("presets"), _ => RebuildMatrix(settings));
            Rebuild(settings);
        }

        void Rebuild(AgesCollisionSettings settings)
        {
            _channels.Clear();
            for (int i = 0; i < AgesCollisionSettings.ChannelCount; i++)
            {
                int channel = i;
                var name = new TextField($"Channel {i}") { value = settings.ChannelName(i), isDelayed = true };
                name.RegisterValueChangedCallback(e =>
                {
                    AgesUndo.Record(settings, "Rename Collision Channel");
                    settings.SetChannelName(channel, e.newValue == $"Channel {channel}" ? null : e.newValue);
                    AgesUndo.Changed(settings);
                    RebuildMatrix(settings);
                });
                _channels.Add(name);
            }
            RebuildMatrix(settings);
        }

        void RebuildMatrix(AgesCollisionSettings settings)
        {
            if (_matrix == null || settings == null) return;
            _matrix.Clear();
            int columns = Mathf.Max(1, settings.NamedChannelCount);
            var head = new VisualElement();
            head.AddToClassList("ages-phys-matrix__row");
            var corner = new Label();
            corner.AddToClassList("ages-phys-matrix__name");
            head.Add(corner);
            for (int c = 0; c < columns; c++)
            {
                var label = new Label(settings.ChannelName(c)) { tooltip = settings.ChannelName(c) };
                label.AddToClassList("ages-phys-matrix__head");
                head.Add(label);
            }
            _matrix.Add(head);
            for (int p = 0; p < settings.presets.Count; p++)
            {
                int preset = p;
                var row = new VisualElement();
                row.AddToClassList("ages-phys-matrix__row");
                var name = new Label(settings.presets[p].name) { tooltip = "In channel " + settings.ChannelName(settings.presets[p].channel) };
                name.AddToClassList("ages-phys-matrix__name");
                row.Add(name);
                for (int c = 0; c < columns; c++)
                {
                    int channel = c;
                    var cell = new Button();
                    cell.AddToClassList("ages-phys-matrix__cell");
                    void Paint()
                    {
                        var x = settings.presets[preset];
                        bool block = (x.blockMask & (1UL << channel)) != 0, overlap = (x.overlapMask & (1UL << channel)) != 0;
                        cell.text = block ? "Block" : overlap ? "Overlap" : "Ignore";
                        cell.EnableInClassList("ages-phys-cell--block", block);
                        cell.EnableInClassList("ages-phys-cell--overlap", !block && overlap);
                    }
                    cell.clicked += () =>
                    {
                        AgesUndo.Record(settings, "Change Collision Response");
                        var x = settings.presets[preset];
                        ulong bit = 1UL << channel;
                        if ((x.blockMask & bit) != 0) { x.blockMask &= ~bit; x.overlapMask |= bit; }
                        else if ((x.overlapMask & bit) != 0) x.overlapMask &= ~bit;
                        else x.blockMask |= bit;
                        settings.presets[preset] = x;
                        AgesUndo.Changed(settings);
                        serializedObject.Update();
                        Paint();
                    };
                    Paint();
                    row.Add(cell);
                }
                _matrix.Add(row);
            }
        }
    }
}
