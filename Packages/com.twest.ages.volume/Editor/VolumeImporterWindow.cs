// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Volumetrics.Editor
{
    /// <summary>Cooks procedural volumes into assets (raw file input comes later).</summary>
    public sealed class VolumeImporterWindow : AgesWindow
    {
        IntegerField m_Resolution;
        FloatField m_VoxelSize;
        IntegerField m_Frames;
        ObjectField m_Target;

        protected override string SystemName => VolumeSystem.Name;
        protected override string SystemPackage => VolumeSystem.Package;

        [MenuItem("Window/AGES/Volumetrics/Volume Importer")]
        public static void Open() => GetWindow<VolumeImporterWindow>("Volume Importer");

        [MenuItem("GameObject/AGES/Volumetrics/Sparse Volume", false, 10)]
        static void CreateVolume(MenuCommand command)
        {
            var go = new GameObject("Sparse Volume");
            go.AddComponent<AgesSparseVolume>();
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Sparse Volume");
            Selection.activeObject = go;
        }

        protected override void BuildContent(VisualElement content)
        {
            m_Resolution = new IntegerField("Resolution (voxels)") { value = 96 };
            m_VoxelSize = new FloatField("Voxel size (m)") { value = 0.05f };
            m_Frames = new IntegerField("Frames") { value = 1 };
            m_Target = new ObjectField("Asset") { objectType = typeof(AgesSparseVolumeAsset), allowSceneObjects = false };
            content.Add(m_Resolution);
            content.Add(m_VoxelSize);
            content.Add(m_Frames);
            content.Add(m_Target);
            var cook = new Button(Cook) { text = "Cook smoke puff" };
            cook.AddToClassList("ages-primary");
            content.Add(cook);
        }

        void Cook()
        {
            var asset = (AgesSparseVolumeAsset)m_Target.value;
            if (asset == null)
            {
                asset = CreateInstance<AgesSparseVolumeAsset>();
                var path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Volumetrics"), "SparseVolume");
                AssetDatabase.CreateAsset(asset, path);
                m_Target.value = asset;
            }
            int n = Mathf.Clamp(m_Resolution.value, 16, 256);
            int frames = Mathf.Clamp(m_Frames.value, 1, 64);
            try
            {
                var data = new float[frames][];
                for (int f = 0; f < frames; f++) data[f] = Puff(n, f / (float)frames);
                var cooked = VolumeSystem.CookDensity(new Vector3Int(n, n, n), Mathf.Max(0.001f, m_VoxelSize.value), data,
                    frames > 1 ? 12f : 0f);
                Undo.RecordObject(asset, "Cook Volume");
                asset.SetCooked(cooked);
                EditorUtility.SetDirty(asset);
                AssetDatabase.SaveAssetIfDirty(asset);
                ShowNotification(new GUIContent($"Cooked {cooked.Length / 1024f / 1024f:F1} MiB"));
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                ShowNotification(new GUIContent("Cook failed: " + e.Message));
            }
        }

        // A noisy ball; `phase` rises it a little for animation.
        static float[] Puff(int n, float phase)
        {
            var v = new float[n * n * n];
            for (int z = 0, i = 0; z < n; z++)
            for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++, i++)
            {
                var p = new Vector3(x, y, z) / n * 2f - Vector3.one;
                p.y -= phase * 0.3f;
                float noise = Mathf.PerlinNoise(p.x * 3f + 7f, p.y * 3f - phase * 2f)
                    * Mathf.PerlinNoise(p.z * 3f + 3f, p.y * 3f + 11f);
                v[i] = Mathf.Clamp01((0.8f - p.magnitude + (noise - 0.25f)) * 3f);
            }
            return v;
        }
    }
}
