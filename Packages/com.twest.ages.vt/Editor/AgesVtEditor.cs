// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEngine;

namespace Ages.Vt.Editor
{
    [CustomEditor(typeof(AgesVirtualTextureVolume))]
    sealed class AgesVirtualTextureVolumeEditor : UnityEditor.Editor
    {
        readonly BoxBoundsHandle _box = new BoxBoundsHandle();

        // Face handles: drag a side of the box instead of scaling about its centre.
        void OnSceneGUI()
        {
            var transform = ((AgesVirtualTextureVolume)target).transform;
            var s = transform.lossyScale;
            using (new Handles.DrawingScope(new Color(0.2f, 0.8f, 1f), Matrix4x4.TRS(Vector3.zero, transform.rotation, Vector3.one)))
            {
                _box.center = Quaternion.Inverse(transform.rotation) * transform.position;
                _box.size = new Vector3(Mathf.Abs(s.x), Mathf.Abs(s.y), Mathf.Abs(s.z));
                EditorGUI.BeginChangeCheck();
                _box.DrawHandle();
                if (EditorGUI.EndChangeCheck())
                    SetBox(transform, _box.center, Vector3.Max(_box.size, Vector3.one * 0.01f), "Resize Virtual Texture Volume");
            }
        }

        // `center` and `size` are in a space with the volume's rotation and no scale.
        static void SetBox(Transform transform, Vector3 center, Vector3 size, string undoName)
        {
            Undo.RecordObject(transform, undoName);
            transform.position = transform.rotation * center;
            var parent = transform.parent != null ? transform.parent.lossyScale : Vector3.one;
            transform.localScale = new Vector3(size.x / Mathf.Abs(parent.x), size.y / Mathf.Abs(parent.y), size.z / Mathf.Abs(parent.z));
        }

        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            var volume = (AgesVirtualTextureVolume)target;
            if (volume.virtualTexture == null)
                EditorGUILayout.HelpBox("Assign a virtual texture asset (Create > AGES > Virtual Texture).", MessageType.Warning);
            if (VtSystem.Error != null) EditorGUILayout.HelpBox(VtSystem.Error, MessageType.Error);
            if (GUILayout.Button(new GUIContent("Fit to selection", "Select the terrain or renderers to cover together with this volume.")))
                FitToSelection(volume);
            using (new EditorGUILayout.HorizontalScope())
            {
                if (GUILayout.Button("Re-render all pages")) AgesVtWorld.Flush();
                if (GUILayout.Button("Debugger")) AgesVtDebuggerWindow.Open();
            }
        }

        // The box around everything else that is selected, in the volume's own rotation.
        static void FitToSelection(AgesVirtualTextureVolume volume)
        {
            var transform = volume.transform;
            var toVolume = Quaternion.Inverse(transform.rotation);
            var min = Vector3.positiveInfinity;
            var max = Vector3.negativeInfinity;
            void Add(Bounds b)
            {
                for (int corner = 0; corner < 8; corner++)
                {
                    var p = b.center + Vector3.Scale(b.extents, new Vector3(
                        (corner & 1) == 0 ? -1 : 1, (corner & 2) == 0 ? -1 : 1, (corner & 4) == 0 ? -1 : 1));
                    var local = toVolume * p;
                    min = Vector3.Min(min, local);
                    max = Vector3.Max(max, local);
                }
            }
            foreach (var go in Selection.gameObjects)
            {
                if (go == volume.gameObject) continue;
                foreach (var renderer in go.GetComponentsInChildren<Renderer>()) Add(renderer.bounds);
                foreach (var terrain in go.GetComponentsInChildren<Terrain>())
                {
                    if (terrain.terrainData == null) continue;
                    var b = terrain.terrainData.bounds;
                    b.center += terrain.transform.position;
                    Add(b);
                }
            }
            if (!(min.x <= max.x))
            {
                Debug.LogWarning("[ages:vt] Select the volume together with the terrain or renderers it should cover.", volume);
                return;
            }
            var size = Vector3.Max(max - min, Vector3.one);   // a flat ground still needs a height
            SetBox(transform, (min + max) * 0.5f, size, "Fit Virtual Texture Volume");
        }

        [MenuItem("GameObject/AGES/Virtual Texturing/Volume", false, 10)]
        static void CreateVolume(MenuCommand command)
        {
            var go = new GameObject("Virtual Texture Volume", typeof(AgesVirtualTextureVolume));
            go.transform.localScale = new Vector3(256, 64, 256);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Virtual Texture Volume");
            Selection.activeObject = go;
        }
    }

    [CustomEditor(typeof(AgesVirtualTexture))]
    sealed class AgesVirtualTextureAssetEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            var asset = (AgesVirtualTexture)target;
            EditorGUILayout.HelpBox($"{asset.TexelSize} texels along the longer side of the volume.", MessageType.None);
        }
    }

    [CustomEditor(typeof(AgesVirtualTextureQuality))]
    sealed class AgesVirtualTextureQualityEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            EditorGUILayout.HelpBox("Used when set on the renderer feature. Changes take effect at the next frame.", MessageType.None);
            DrawDefaultInspector();
        }
    }

    [CustomEditor(typeof(AgesVirtualTextureWriter))]
    [CanEditMultipleObjects]
    sealed class AgesVirtualTextureWriterEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            if (GUILayout.Button(new GUIContent("Repaint pages", "Render again the pages under this writer, after a material or mesh change.")))
                foreach (var o in targets) ((AgesVirtualTextureWriter)o).Repaint();
        }
    }

    [CustomEditor(typeof(Rendering.AgesVtRendererFeature))]
    sealed class AgesVtRendererFeatureEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            if (GUILayout.Button("Debugger")) AgesVtDebuggerWindow.Open();
        }
    }

    /// <summary>What the last update did.</summary>
    public sealed class AgesVtDebuggerWindow : EditorWindow
    {
        [MenuItem("Window/AGES/Virtual Texturing/Virtual Texture Debugger")]
        public static void Open() => GetWindow<AgesVtDebuggerWindow>("VT Debugger");

        void OnInspectorUpdate() => Repaint();

        void OnGUI()
        {
            if (!AgesVtWorld.HasVolumes)
            {
                EditorGUILayout.HelpBox("No virtual texture volume is active.", MessageType.Info);
                return;
            }
            AgesVtWorld.ShowMipLevels = EditorGUILayout.Toggle(new GUIContent("Color by mip level", "Tints AGES/Virtual Texture/Lit surfaces by the level of the page they show."), AgesVtWorld.ShowMipLevels);
            var s = AgesVtWorld.Statistics;
            EditorGUILayout.LabelField("Update", AgesVtWorld.Frame.ToString());
            EditorGUILayout.LabelField("Pages requested", s.requested_pages.ToString());
            EditorGUILayout.LabelField("already resident", s.resident_pages.ToString());
            EditorGUILayout.LabelField("Pages rendered", s.produced_pages.ToString());
            EditorGUILayout.LabelField("waiting for a budget", s.throttled_pages.ToString());
            EditorGUILayout.LabelField("no free slot", s.failed_pages.ToString());
            EditorGUILayout.LabelField("Page-table writes", s.write_count.ToString());
            EditorGUILayout.LabelField("Bad feedback words", s.invalid_words.ToString());
            if (s.failed_pages > 0)
                EditorGUILayout.HelpBox("The atlas is full: raise the pool width of the virtual texture, or lower its size.", MessageType.Warning);
            if (GUILayout.Button("Re-render all pages")) AgesVtWorld.Flush();
        }
    }
}
