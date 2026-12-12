// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cloth.EditorTools
{
    /// <summary>Makes a cloth asset (and optionally the component) from a skinned mesh.</summary>
    public sealed class CreateClothAssetWindow : AgesWindow
    {
        SkinnedMeshRenderer _renderer;
        Mesh _simMesh;
        int _submesh = -1;
        ClothPinMode _pin = ClothPinMode.TopBand;
        float _weldMillimetres = 0.5f, _pinBand = 0.06f, _maxDistance = 1f;
        int _channel;
        ClothPreset _preset = ClothPreset.Cape;
        bool _addComponent = true;

        [MenuItem("Window/AGES/Cloth/Create Cloth Asset")]
        [AgesTool(ClothSystem.Package, "Create Cloth Asset…", Description = "Cook a cloth from a skinned mesh", Order = 1)]
        public static void Open() => Open(Selection.activeGameObject ? Selection.activeGameObject.GetComponent<SkinnedMeshRenderer>() : null);

        public static void Open(SkinnedMeshRenderer renderer)
        {
            var window = GetWindow<CreateClothAssetWindow>();
            window.titleContent = new GUIContent("Create Cloth Asset");
            if (renderer)
            {
                window._renderer = renderer;
                window.rootVisualElement.Clear();
                window.CreateGUI();
            }
        }

        protected override string SystemName => ClothSystem.Name;
        protected override string SystemPackage => ClothSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.cloth/Documentation~/index.md";

        protected override void BuildContent(VisualElement content)
        {
            content.Add(MakeClothUi.Build(issues => Issues.Set(new List<AgesIssue>(issues))));
            var renderer = new ObjectField("Skinned mesh") { objectType = typeof(SkinnedMeshRenderer), value = _renderer };
            renderer.RegisterValueChangedCallback(e => _renderer = e.newValue as SkinnedMeshRenderer);
            content.Add(renderer);
            var submesh = new IntegerField("Submesh (-1 = all)") { value = _submesh };
            submesh.RegisterValueChangedCallback(e => _submesh = e.newValue);
            content.Add(submesh);
            var sim = new ObjectField("Sim mesh (optional)") { objectType = typeof(Mesh), value = _simMesh };
            sim.tooltip = "A low-poly mesh in the same space as the skinned mesh; empty = weld the render mesh.";
            sim.RegisterValueChangedCallback(e => _simMesh = e.newValue as Mesh);
            content.Add(sim);
            var weld = new FloatField("Weld tolerance (mm)") { value = _weldMillimetres };
            weld.RegisterValueChangedCallback(e => _weldMillimetres = e.newValue);
            content.Add(weld);
            var pin = new EnumField("Pinning", _pin);
            pin.RegisterValueChangedCallback(e => _pin = (ClothPinMode)e.newValue);
            content.Add(pin);
            var band = new FloatField("Pinned top band (fraction)") { value = _pinBand };
            band.RegisterValueChangedCallback(e => _pinBand = e.newValue);
            content.Add(band);
            var channel = new IntegerField("Vertex color channel (0..3)") { value = _channel };
            channel.RegisterValueChangedCallback(e => _channel = Mathf.Clamp(e.newValue, 0, 3));
            content.Add(channel);
            var distance = new FloatField("Max distance (m)") { value = _maxDistance };
            distance.RegisterValueChangedCallback(e => _maxDistance = e.newValue);
            content.Add(distance);
            var preset = new EnumField("Settings preset", _preset);
            preset.RegisterValueChangedCallback(e => _preset = (ClothPreset)e.newValue);
            content.Add(preset);
            var add = new Toggle("Add AgesCloth component") { value = _addComponent };
            add.RegisterValueChangedCallback(e => _addComponent = e.newValue);
            content.Add(add);
            content.Add(new Button(CreateFromWindow) { text = "Create and cook" });
        }

        void CreateFromWindow()
        {
            try
            {
                if (!_renderer || !_renderer.sharedMesh) throw new ArgumentException("pick a SkinnedMeshRenderer with a mesh");
                var options = ClothBuildOptions.Default;
                options.submeshes = _submesh >= 0 ? new[] { _submesh } : null;
                options.simMesh = _simMesh;
                options.weldTolerance = Mathf.Max(0, _weldMillimetres) * 0.001f;
                options.pin = _pin;
                options.pinBand = _pinBand;
                options.maxDistance = _maxDistance;
                options.colorChannel = _channel;
                string path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.ForObject(_renderer, "Cloth"), _renderer.name + "Cloth");
                var asset = Create(_renderer, options, _preset, path);
                if (_addComponent)
                {
                    var cloth = _renderer.GetComponent<AgesCloth>();
                    if (!cloth) cloth = Undo.AddComponent<AgesCloth>(_renderer.gameObject);
                    else Undo.RecordObject(cloth, "Assign cloth asset");
                    cloth.asset = asset;
                    ClothPresets.Apply(cloth, _preset);
                    EditorUtility.SetDirty(cloth);
                }
                Selection.activeObject = asset;
                Issues.Set(AgesClothValidator.Check(asset));
            }
            catch (Exception e)
            {
                Issues.Set(new List<AgesIssue> { AgesIssue.Error(e.Message) });
            }
        }

        /// <summary>
        /// Builds, cooks and saves a cloth asset with its default settings. <paramref name="path"/>
        /// null keeps it in memory. Cook errors are left in the asset's CookError.
        /// </summary>
        public static AgesClothAsset Create(SkinnedMeshRenderer renderer, ClothBuildOptions options, ClothPreset preset,
            string path = null)
        {
            var asset = CreateInstance<AgesClothAsset>();
            asset.name = path != null ? Path.GetFileNameWithoutExtension(path) : renderer.name + "Cloth";
            ClothBuilder.Build(asset, renderer, options);
            var settings = ClothPresets.Create(preset);
            asset.defaultSettings = settings;
            if (path != null)
            {
                AssetDatabase.CreateAsset(asset, path);
                AssetDatabase.AddObjectToAsset(settings, asset);
            }
            asset.Cook();
            if (path != null)
            {
                EditorUtility.SetDirty(asset);
                AssetDatabase.SaveAssetIfDirty(asset);
            }
            return asset;
        }
    }
}
